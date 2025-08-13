#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "ext2fs.h"

#define MAX_PATH 4096
#define MAX_FILES 1000

struct action {
    uint32_t timestamp;
    char action_type[10];
    char args[2][EXT2_MAX_NAME_LENGTH + 1];
    uint32_t affected_dirs[10];
    uint32_t affected_inodes[10];
    int dir_count;
    int inode_count;
};

struct file_entry {
    uint32_t inode;
    char name[EXT2_MAX_NAME_LENGTH + 1];
    uint32_t parent_inode;
    uint8_t is_dir;
    uint8_t is_deleted;
    uint8_t is_ghost;  
    struct ext2_inode inode_data;
};

struct file_entry files[MAX_FILES];
int file_count = 0;

struct ghost_entry {
    uint32_t inode;
    char name[EXT2_MAX_NAME_LENGTH + 1];
    uint8_t is_dir;
    uint32_t parent_inode;
};

struct ghost_entry ghost_entries[1000];
int ghost_count = 0;

void read_block(FILE *img, uint32_t block_num, uint32_t block_size, void *buf) {
    fseek(img, block_num * block_size, SEEK_SET);
    fread(buf, block_size, 1, img);
}

void read_inode(FILE *img, struct ext2_super_block *sb, struct ext2_block_group_descriptor *bgdt, uint32_t inode_num, struct ext2_inode *inode) {
    uint32_t block_size = EXT2_UNLOG(sb->log_block_size);
    uint32_t group = (inode_num - 1) / sb->inodes_per_group;
    uint32_t index = (inode_num - 1) % sb->inodes_per_group;
    uint32_t inode_table_block = bgdt[group].inode_table;
    uint32_t offset = inode_table_block * block_size + index * sb->inode_size;
    fseek(img, offset, SEEK_SET);
    fread(inode, sizeof(struct ext2_inode), 1, img);
}
 
void add_file_entry(uint32_t inode_num, const char* name, uint32_t parent_inode, uint8_t is_dir, uint8_t is_ghost, struct ext2_inode* inode_data) {
    for (int i = 0; i < file_count; i++) {
        if (files[i].inode == inode_num) {
            if (name && strlen(name) > 0) {
                strcpy(files[i].name, name);
            }
            if (parent_inode > 0) {
                files[i].parent_inode = parent_inode;
            }
            files[i].is_ghost = is_ghost;
            if (inode_data) {
                files[i].inode_data = *inode_data;
                files[i].is_deleted = (inode_data->deletion_time > 0);
            }
            return;
        }
    }

    if (file_count < MAX_FILES) {
        files[file_count].inode = inode_num;
        if (name && strlen(name) > 0) {
            strcpy(files[file_count].name, name);
        } else if (inode_num == EXT2_ROOT_INODE) {
            strcpy(files[file_count].name, "root");
        } else {
            sprintf(files[file_count].name, "inode_%u", inode_num);
        }
        files[file_count].parent_inode = parent_inode;
        files[file_count].is_dir = is_dir;
        files[file_count].is_ghost = is_ghost;
        if (inode_data) {
            files[file_count].inode_data = *inode_data;
            files[file_count].is_deleted = (inode_data->deletion_time > 0);
        } else {
            files[file_count].is_deleted = 0;
        }
        file_count++;
    }
}

struct file_entry* find_file_by_inode(uint32_t inode_num) {
    for (int i = 0; i < file_count; i++) {
        if (files[i].inode == inode_num) {
            return &files[i];
        }
    }
    return NULL;
}

void build_full_path_from_files(uint32_t inode_num, char* full_path) {
    if (inode_num == EXT2_ROOT_INODE) {
        strcpy(full_path, "/");
        return;
    }
    
    char path_components[10][EXT2_MAX_NAME_LENGTH + 1];
    int depth = 0;
    uint32_t current_inode = inode_num;
    
    while (current_inode != EXT2_ROOT_INODE && depth < 10) {
        struct file_entry* file = find_file_by_inode(current_inode);
        if (file) {
            strcpy(path_components[depth], file->name);
            current_inode = file->parent_inode;
            depth++;
            
            if (file->parent_inode == 0) {
                return;
            }
        } else {
            sprintf(path_components[depth], "inode_%u", current_inode);
            break;
        }
    }
    
    strcpy(full_path, "");
    for (int i = depth - 1; i >= 0; i--) {
        strcat(full_path, "/");
        strcat(full_path, path_components[i]);
    }
    
    if (strlen(full_path) == 0) {
        sprintf(full_path, "/inode_%u", inode_num);
    }
}


void collect_all_files(FILE *img, struct ext2_super_block *sb, struct ext2_block_group_descriptor *bgdt, uint32_t block_size) {

    for (uint32_t inode_num = 1; inode_num <= sb->inode_count; inode_num++) {
        struct ext2_inode inode;
        read_inode(img, sb, bgdt, inode_num, &inode);
        
        if ((inode.mode & 0xF000) == 0) continue; 
        
        uint8_t is_dir = ((inode.mode & 0xF000) == 0x4000) ? 1 : 0;
        add_file_entry(inode_num, NULL, 0, is_dir, 0, &inode);
        
    }

    for (uint32_t dir_inode = EXT2_ROOT_INODE; dir_inode <= sb->inode_count; dir_inode++) {
        struct ext2_inode dir;
        read_inode(img, sb, bgdt, dir_inode, &dir);
        
        if ((dir.mode & 0xF000) != 0x4000) continue;    
        
        for (int i = 0; i < 12; i++) {
            if (dir.direct_blocks[i] == 0) continue;
            uint8_t *block = malloc(block_size);
            read_block(img, dir.direct_blocks[i], block_size, block);
            
            uint32_t offset = 0;
            while (offset < block_size) {
                struct ext2_dir_entry *entry = (struct ext2_dir_entry *)(block + offset);
                if (entry->length == 0) break;
                
                if (entry->name_length > 0) {
                    char name[EXT2_MAX_NAME_LENGTH + 1] = {0};
                    memcpy(name, entry->name, entry->name_length);
                    name[entry->name_length] = '\0';
                    
                    if (strcmp(name, ".") != 0 && strcmp(name, "..") != 0) {
                        if (entry->inode > 0) {
                            uint8_t is_dir = (entry->file_type == EXT2_D_DTYPE) ? 1 : 0;
                            add_file_entry(entry->inode, name, dir_inode, is_dir, 0, NULL);
                            struct file_entry* existing = find_file_by_inode(entry->inode);
                            if (existing) {
                                existing->is_dir = is_dir;
                            }
                        }
                    }
                }
                
                uint32_t actual_size = (8 + entry->name_length + 3) & ~3;
                uint32_t next_entry_offset = offset + entry->length;
                
                for (uint32_t ghost_offset = offset + actual_size; 
                     ghost_offset <= next_entry_offset - 8; 
                     ghost_offset += 4) { 
                    
                    struct ext2_dir_entry *ghost = (struct ext2_dir_entry *)(block + ghost_offset);

                    if (ghost->name_length > 0 && ghost->name_length <= EXT2_MAX_NAME_LENGTH && 
                        ghost_offset + 8 + ghost->name_length <= next_entry_offset) {
                        
                        char ghost_name[EXT2_MAX_NAME_LENGTH + 1] = {0};
                        memcpy(ghost_name, ghost->name, ghost->name_length);
                        ghost_name[ghost->name_length] = '\0';

                        if (strcmp(ghost_name, ".") != 0 && strcmp(ghost_name, "..") != 0) {
                            if (ghost->inode > 0 && ghost->inode <= sb->inode_count) {
                                struct file_entry* file = find_file_by_inode(ghost->inode);
                                if (file && file->parent_inode == 0) {
                                    strcpy(file->name, ghost_name);
                                    file->parent_inode = dir_inode;
                                    file->is_ghost = 1;
                                    file->is_dir = (ghost->file_type == EXT2_D_DTYPE) ? 1 : 0;
                                    
                                } else if (file && file->parent_inode > 0) {
                                    if (ghost_count < 1000) {
                                        ghost_entries[ghost_count].inode = ghost->inode;
                                        strcpy(ghost_entries[ghost_count].name, ghost_name);
                                        ghost_entries[ghost_count].is_dir = (ghost->file_type == EXT2_D_DTYPE) ? 1 : 0;
                                        ghost_entries[ghost_count].parent_inode = dir_inode;
                                        ghost_count++;
                                    }
                                } else if (file == NULL) {
                                    if (ghost_count < 1000) {
                                        ghost_entries[ghost_count].inode = ghost->inode;
                                        strcpy(ghost_entries[ghost_count].name, ghost_name);
                                        ghost_entries[ghost_count].is_dir = (ghost->file_type == EXT2_D_DTYPE) ? 1 : 0;
                                        ghost_entries[ghost_count].parent_inode = dir_inode;
                                        ghost_count++;
                                    }
                                }

                                if (ghost_count < 1000) {
                                    int already_added = 0;
                                    for (int k = 0; k < ghost_count; k++) {
                                        if (ghost_entries[k].inode == ghost->inode && 
                                            ghost_entries[k].parent_inode == dir_inode &&
                                            strcmp(ghost_entries[k].name, ghost_name) == 0) {
                                            already_added = 1;
                                            break;
                                        }
                                    }
                                    if (!already_added) {
                                        ghost_entries[ghost_count].inode = ghost->inode;
                                        strcpy(ghost_entries[ghost_count].name, ghost_name);
                                        ghost_entries[ghost_count].is_dir = (ghost->file_type == EXT2_D_DTYPE) ? 1 : 0;
                                        ghost_entries[ghost_count].parent_inode = dir_inode;
                                        ghost_count++;
                                    }
                                }
                            } else if (ghost->inode == 0) {
                                if (ghost_count < 1000) {
                                    ghost_entries[ghost_count].inode = ghost->inode;
                                    strcpy(ghost_entries[ghost_count].name, ghost_name);
                                    ghost_entries[ghost_count].is_dir = (ghost->file_type == EXT2_D_DTYPE) ? 1 : 0;
                                    ghost_entries[ghost_count].parent_inode = dir_inode;
                                    ghost_count++;
                                }
                            }
                        }
                    }
                     }
                
                offset += entry->length;
            }
            
            for (uint32_t scan_offset = offset; scan_offset <= block_size - 8; scan_offset += 4) {
                struct ext2_dir_entry *potential = (struct ext2_dir_entry *)(block + scan_offset);
                
                if (potential->name_length > 0 && potential->name_length <= EXT2_MAX_NAME_LENGTH && 
                    scan_offset + 8 + potential->name_length <= block_size) {
                    
                    char potential_name[EXT2_MAX_NAME_LENGTH + 1] = {0};
                    memcpy(potential_name, potential->name, potential->name_length);
                    potential_name[potential->name_length] = '\0';
                    
                    if (strcmp(potential_name, ".") != 0 && strcmp(potential_name, "..") != 0) {
                        if (potential->inode > 0 && potential->inode <= sb->inode_count) {
                            struct file_entry* file = find_file_by_inode(potential->inode);
                            if (file && file->parent_inode == 0) {
                                strcpy(file->name, potential_name);
                                file->parent_inode = dir_inode;
                                file->is_ghost = 1;
                                file->is_dir = (potential->file_type == EXT2_D_DTYPE) ? 1 : 0;
                                
                            }
                        }
                    }
                }
            }
            
            free(block);
        }
    }
}

void print_history(FILE *img, struct action *action, int* count, struct ext2_super_block *sb, struct ext2_block_group_descriptor *bgdt, uint32_t block_size) {

    for (int i = 0; i < file_count; i++) {
        struct file_entry* file = &files[i];
        
        if ((file->inode_data.mode & 0xF000) == 0) continue;
        
        // ADDED IF CHECK TO SKIP FILES WITH INVALID PARENT RELATIONSHIPS (EXCEPT ROOT)
        if (file->parent_inode == 0 && file->inode != EXT2_ROOT_INODE) continue;
        // ADDED IF CHECK TO SKIP ROOT DIRECTORY CREATION SINCE IT ALWAYS EXISTS
        if (file->inode == EXT2_ROOT_INODE) continue;
        
        if (file->inode_data.access_time > 0) {
            action[*count].timestamp = file->inode_data.access_time;
            
            char creation_path[MAX_PATH];
            uint32_t creation_parent = file->parent_inode;
            
            uint32_t earliest_parent = 0;
            char earliest_name[EXT2_MAX_NAME_LENGTH + 1] = {0};
            
            for (int j = 0; j < ghost_count; j++) {
                if (ghost_entries[j].inode == file->inode) {
                    if (earliest_parent == 0 || ghost_entries[j].parent_inode < earliest_parent) {
                        earliest_parent = ghost_entries[j].parent_inode;
                        strcpy(earliest_name, ghost_entries[j].name);
                    }
                }
            }
            
            if (earliest_parent > 0) {
                char orig_dir_path[MAX_PATH];
                build_full_path_from_files(earliest_parent, orig_dir_path);
                if (strcmp(orig_dir_path, "/") == 0) {
                    sprintf(creation_path, "/%s", earliest_name);
                } else {
                    sprintf(creation_path, "%s/%s", orig_dir_path, earliest_name);
                }
                creation_parent = earliest_parent;
            } else {
                //ADDED A STRCMP TO CHECK IF THE PARENT PATH IS THE ROOT DIRECTORY
                char parent_path[MAX_PATH];
                build_full_path_from_files(file->parent_inode, parent_path);
                strcmp(parent_path, "/") == 0 ? sprintf(creation_path, "/%s", file->name) : sprintf(creation_path, "%s/%s", parent_path, file->name);
                creation_parent = file->parent_inode;
            }
            
            if (file->is_dir) {
                strcpy(action[*count].action_type, "mkdir");
            } else {
                strcpy(action[*count].action_type, "touch");
            }
            
            strcpy(action[*count].args[0], creation_path);
            action[*count].affected_dirs[0] = creation_parent;
            action[*count].affected_inodes[0] = file->inode;
            action[*count].dir_count = 1;
            action[*count].inode_count = 1;
            (*count)++;
        }
    }
    
    for (int i = 0; i < file_count; i++) {
        struct file_entry* file = &files[i];
        
        if ((file->inode_data.mode & 0xF000) == 0 || file->is_deleted) continue;
        
        struct location {
            uint32_t parent;
            char name[EXT2_MAX_NAME_LENGTH + 1];
            int is_current;
        } locations[10];
        int loc_count = 0;
        
        for (int j = 0; j < ghost_count; j++) {
            if (ghost_entries[j].inode == file->inode && loc_count < 10) {
                locations[loc_count].parent = ghost_entries[j].parent_inode;
                strcpy(locations[loc_count].name, ghost_entries[j].name);
                locations[loc_count].is_current = 0;
                loc_count++;
            }
        }
        
        if (loc_count < 10) {
            locations[loc_count].parent = file->parent_inode;
            strcpy(locations[loc_count].name, file->name);
            locations[loc_count].is_current = 1;
            loc_count++;
        }
        
        if (loc_count > 1) {
            for (int j = 0; j < loc_count - 1; j++) {
                for (int k = 0; k < loc_count - j - 1; k++) {
                    if (locations[k].parent > locations[k + 1].parent) {
                        struct location temp;
                        temp.parent = locations[k].parent;
                        strcpy(temp.name, locations[k].name);
                        temp.is_current = locations[k].is_current;
                        
                        locations[k].parent = locations[k + 1].parent;
                        strcpy(locations[k].name, locations[k + 1].name);
                        locations[k].is_current = locations[k + 1].is_current;
                        
                        locations[k + 1].parent = temp.parent;
                        strcpy(locations[k + 1].name, temp.name);
                        locations[k + 1].is_current = temp.is_current;
                    }
                }
            }
            
            for (int j = 0; j < loc_count - 1; j++) {
                char source_path[MAX_PATH], dest_path[MAX_PATH];
                char source_dir_path[MAX_PATH], dest_dir_path[MAX_PATH];
                
                build_full_path_from_files(locations[j].parent, source_dir_path);
                if (strcmp(source_dir_path, "/") == 0) {
                    sprintf(source_path, "/%s", locations[j].name);
                } else {
                    sprintf(source_path, "%s/%s", source_dir_path, locations[j].name);
                }
                
                build_full_path_from_files(locations[j + 1].parent, dest_dir_path);
                if (strcmp(dest_dir_path, "/") == 0) {
                    sprintf(dest_path, "/%s", locations[j + 1].name);
                } else {
                    sprintf(dest_path, "%s/%s", dest_dir_path, locations[j + 1].name);
                }

                uint32_t move_time = file->inode_data.change_time - (loc_count - j - 2) * 10;
                
                action[*count].timestamp = move_time;
                strcpy(action[*count].action_type, "mv");
                sprintf(action[*count].args[0], "%s %s", source_path, dest_path);
                action[*count].affected_dirs[0] = locations[j].parent;
                action[*count].affected_dirs[1] = locations[j + 1].parent;
                action[*count].affected_inodes[0] = file->inode;
                action[*count].dir_count = 2;
                action[*count].inode_count = 1;
                (*count)++;
            }
        }
    }
    
    for (int i = 0; i < file_count; i++) {
        struct file_entry* file = &files[i];
        
        if ((file->inode_data.mode & 0xF000) == 0) continue;
        
        if (file->inode_data.deletion_time > 0) {
            char deletion_path[MAX_PATH];
            build_full_path_from_files(file->inode, deletion_path);
            
            action[*count].timestamp = file->inode_data.deletion_time;
            strcpy(action[*count].action_type, file->is_dir ? "rmdir" : "rm");
            strcpy(action[*count].args[0], deletion_path);
            action[*count].affected_dirs[0] = file->parent_inode;
            action[*count].affected_inodes[0] = file->inode;
            action[*count].dir_count = 1;
            action[*count].inode_count = 1;
            (*count)++;
        }
    }

    for (int i = 0; i < *count - 1; i++) {
        for (int j = 0; j < *count - i - 1; j++) {
            if (action[j].timestamp > action[j + 1].timestamp) {
                struct action temp = action[j];
                action[j] = action[j + 1];
                action[j + 1] = temp;
            }
        }
    }
}

void print_tree_enhanced(uint32_t dir_inode, int depth, FILE *out) {
    static int first_output = 1;
    
    if (depth == 1) {
        if (first_output) {
            fprintf(out, "- %u:root/", dir_inode);
            first_output = 0;
        } else {
            fprintf(out, "\n- %u:root/", dir_inode);
        }
    }
    
    uint32_t printed_ghost_inodes[1000];
    int printed_ghost_count = 0;
    
    for (int i = 0; i < file_count; i++) {
        struct file_entry* file = &files[i];
        
        if (file->parent_inode != dir_inode) continue;
        
        int show_as_ghost = file->is_ghost || file->is_deleted;
        
        if (show_as_ghost) {
            fprintf(out, "\n");
            for (int d = 0; d < depth+1; d++) fprintf(out, "-");
            fprintf(out, " (%u:%s", file->inode, file->name);
            if (file->is_dir) fprintf(out, "/");
            fprintf(out, ")");
            
            if (printed_ghost_count < 1000) {
                printed_ghost_inodes[printed_ghost_count] = file->inode;
                printed_ghost_count++;
            }
        }
    }
    
    for (int i = 0; i < ghost_count; i++) {
        struct ghost_entry* ghost = &ghost_entries[i];
        
        if (ghost->parent_inode != dir_inode) continue;
        
        int has_file_entry = 0;
        for (int j = 0; j < file_count; j++) {
            if (files[j].inode == ghost->inode && files[j].parent_inode == dir_inode) {
                has_file_entry = 1;
                break;
            }
        }
        
        int already_printed = 0;
        for (int j = 0; j < printed_ghost_count; j++) {
            if (printed_ghost_inodes[j] == ghost->inode) {
                already_printed = 1;
                break;
            }
        }
        
        if (!has_file_entry && !already_printed) {
            fprintf(out, "\n");
            for (int d = 0; d < depth+1; d++) fprintf(out, "-");
            fprintf(out, " (%u:%s", ghost->inode, ghost->name);
            if (ghost->is_dir) fprintf(out, "/");
            fprintf(out, ")");
            
            if (printed_ghost_count < 1000) {
                printed_ghost_inodes[printed_ghost_count] = ghost->inode;
                printed_ghost_count++;
            }
        }
    }
    
    for (int i = 0; i < file_count; i++) {
        struct file_entry* file = &files[i];
        
        if (file->parent_inode == dir_inode || file->is_deleted || file->is_dir) continue;
        
        int already_printed = 0;
        for (int j = 0; j < printed_ghost_count; j++) {
            if (printed_ghost_inodes[j] == file->inode) {
                already_printed = 1;
                break;
            }
        }
        
        if (already_printed) continue;
        
        if (file->inode_data.change_time > file->inode_data.access_time) {
            
            for (int j = 0; j < file_count; j++) {
                if (i == j) continue;
                
                struct file_entry* other_file = &files[j];
                
                if (other_file->parent_inode == dir_inode && !other_file->is_deleted && !other_file->is_dir) {
                    
                    char file_base[64], other_base[64];
                    sscanf(file->name, "%[^0-9.]", file_base);
                    sscanf(other_file->name, "%[^0-9.]", other_base);
                    
                    if (strlen(file_base) > 0 && strlen(other_base) > 0 && 
                        strcmp(file_base, other_base) == 0 &&
                        other_file->inode_data.access_time > file->inode_data.change_time) {
                        
                        fprintf(out, "\n");
                        for (int d = 0; d < depth+1; d++) fprintf(out, "-");
                        fprintf(out, " (%u:%s)", file->inode, file->name);
                        
                        if (printed_ghost_count < 1000) {
                            printed_ghost_inodes[printed_ghost_count] = file->inode;
                            printed_ghost_count++;
                        }
                        
                        break; 
                    }
                }
            }
        }
    }
    
    for (int i = 0; i < file_count; i++) {
        struct file_entry* file = &files[i];
        
        if (file->parent_inode != dir_inode) continue;
        
        int show_as_ghost = file->is_ghost || file->is_deleted;
        
        if (!show_as_ghost) {
            fprintf(out, "\n");
            for (int d = 0; d < depth+1; d++) fprintf(out, "-");
            fprintf(out, " %u:%s", file->inode, file->name);
            if (file->is_dir) fprintf(out, "/");
            
            if (file->is_dir && !file->is_deleted) {
                print_tree_enhanced(file->inode, depth + 1, out);
            }
        }
    }
}

void read_superblock(FILE *img, struct ext2_super_block *sb) {
    fseek(img, EXT2_SUPER_BLOCK_POSITION, SEEK_SET);
    fread(sb, sizeof(struct ext2_super_block), 1, img);
}


void read_bgdt(FILE *img, struct ext2_super_block *sb, struct ext2_block_group_descriptor *bgdt) {
    uint32_t block_size = EXT2_UNLOG(sb->log_block_size);
    uint32_t bgdt_offset = (block_size == EXT2_BOOT_BLOCK_SIZE) ? (2 * EXT2_BOOT_BLOCK_SIZE) : block_size;
    
    uint32_t num_groups = (sb->block_count + sb->blocks_per_group - 1) / sb->blocks_per_group;
    
    fseek(img, bgdt_offset, SEEK_SET);
    fread(bgdt, sizeof(struct ext2_block_group_descriptor) * num_groups, 1, img);
}

int main(int argc, char *argv[]) {
    FILE *img = fopen(argv[1], "rb");
    FILE *state_out = fopen(argv[2], "w");
    FILE *history_out = fopen(argv[3], "w");
    struct ext2_super_block sb;
    
    read_superblock(img, &sb);
    
    uint32_t num_groups = (sb.block_count + sb.blocks_per_group - 1) / sb.blocks_per_group;
    struct ext2_block_group_descriptor *bgdt = malloc(sizeof(struct ext2_block_group_descriptor) * num_groups);
    
    read_bgdt(img, &sb, bgdt);


    uint32_t block_size = EXT2_UNLOG(sb.log_block_size);
    collect_all_files(img, &sb, bgdt, block_size);


    print_tree_enhanced(EXT2_ROOT_INODE, 1, state_out);


    struct action action[1000]; //CHANGED FROM 100 TO 1000
    int count = 0;
    print_history(img, action, &count, &sb, bgdt, block_size);
    
    for (int i = 0; i < count; i++) {
        if (strcmp(action[i].action_type, "mv") == 0) {

            if (action[i].dir_count > 1) {
                fprintf(history_out, "%u %s [%s] [%u %u] [%u]", action[i].timestamp, action[i].action_type, action[i].args[0],action[i].affected_dirs[0], action[i].affected_dirs[1], action[i].affected_inodes[0]);
            } else {
                fprintf(history_out, "%u %s [%s] [%u] [%u]", action[i].timestamp, action[i].action_type, action[i].args[0], action[i].affected_dirs[0], action[i].affected_inodes[0]);
            }
        } else {

            if(strlen(action[i].args[0]) == 1){
                continue;
            }
            fprintf(history_out, "%u %s [%s] [%u] [%u]", action[i].timestamp, action[i].action_type, action[i].args[0], action[i].affected_dirs[0], action[i].affected_inodes[0]);
        }
        if (i < count - 1) {
            fprintf(history_out, "\n");
        }
    }

    free(bgdt);
    fclose(img);
    fclose(state_out);
    fclose(history_out);
    return 0;
}
