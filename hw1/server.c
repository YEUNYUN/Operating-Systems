#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <sys/types.h>
#include "game_structs.h"
#include "print_output.h"
#include <stdbool.h>
#include <poll.h>
#define PIPE(fd) socketpair(AF_UNIX, SOCK_STREAM, 0, fd)

typedef struct {
    int fd;
    pid_t pid;
    char character;
} player_info;
typedef struct {
	int success;
	coordinate position;
} mark_result;

bool check_win(char **grid, int width, int height, int streak_size, 
              coordinate position, char player_char);
void send_game_state(player_info player, char **grid, int width, int height, 
                   int filled_count, int success);
mark_result process_mark(player_info player, coordinate position, char **grid, 
                int width, int height, int *filled_count);
void cleanup(player_info *players, int player_count, char **grid, int height);

int main() {
    int width, height, streak_size, player_count;
    scanf("%d %d %d %d", &width, &height, &streak_size, &player_count);

    char **grid = malloc(height * sizeof(char *));
    for (int i = 0; i < height; i++) {
        grid[i] = malloc(width * sizeof(char));
        for (int j = 0; j < width; j++) {
            grid[i][j] = '.';
        }
    }

    player_info *players = malloc(player_count * sizeof(player_info));
    struct pollfd *poll_fds = malloc(player_count * sizeof(struct pollfd));
    for (int i = 0; i < player_count; i++) {
        char character;
        int arg_count;
        scanf(" %c %d", &character, &arg_count);

        char **args = malloc((arg_count + 2) * sizeof(char *));
        args[0] = malloc(256 * sizeof(char));
        scanf("%255s", args[0]);

        for (int j = 1; j <= arg_count; j++) {
            args[j] = malloc(256 * sizeof(char));
            scanf("%255s", args[j]);
        }
        args[arg_count + 1] = NULL;

        int fd[2];
        PIPE(fd);

        pid_t pid = fork();

        if (pid == 0) {
            close(fd[0]);
            dup2(fd[1], STDIN_FILENO);
            dup2(fd[1], STDOUT_FILENO);
            execvp(args[0], args);
        }

        close(fd[1]);
        players[i].fd = fd[0];
        players[i].pid = pid;
        players[i].character = character;

	poll_fds[i].fd = fd[0];
	poll_fds[i].events = POLLIN;
	poll_fds[i].revents = 0;

        for (int j = 0; j <= arg_count; j++) {
            free(args[j]);
        }
        free(args);
    }

    int game_over = 0;
    char winner = '\0';
    int filled_count = 0;

    while (!game_over) {
        int play = poll(poll_fds,player_count, 1);

       	


        if (play > 0) {
            for (int i = 0; i < player_count; i++) {
                if (poll_fds[i].revents & POLLIN) {
                    cm message;
                    ssize_t bytes_read = read(players[i].fd, &message, sizeof(cm));
                    

                    cmp client_msg = {players[i].pid, &message};
                    print_output(&client_msg, NULL, NULL, 0);
		    
                    if (message.type == START) {
                        send_game_state(players[i], grid, width, height, filled_count, 0);
                    } else if (message.type == MARK) {
                        mark_result mark;
		        mark = process_mark(players[i], message.position, grid, width, height, &filled_count);
		        //print_grid(grid,width,height);
                        if (mark.success && check_win(grid, width, height, streak_size, 
                            message.position, players[i].character)) {
                            game_over = 1;
                            winner = players[i].character;
			   // printf(" %c WON !!! %c WON !!! \n", players[i].character,players[i].character);
                        } else if (filled_count == width * height) {
                            game_over = 1; 
                        }
                    }
                }
            }
        }
    }

    sm end_message = {END, 0, filled_count};
    for (int i = 0; i < player_count; i++) {
        smp server_msg = {players[i].pid, &end_message};
        print_output(NULL, &server_msg, NULL, 0);
        write(players[i].fd, &end_message, sizeof(sm));
    }

    if (winner != '\0') {
        printf("Winner: Player%c\n", winner);
	game_over = 1;
	return 0;
    } else {
        printf("Draw\n");
	game_over = 1;
	return 0;
    }

    cleanup(players, player_count, grid, height);
    return 0;
}

bool check_win(char **grid, int width, int height, int streak_size, 
              coordinate position, char player_char) {
    int x = position.x;
    int y = position.y;
    
    int directions[4][2] = {{1, 0}, {0, 1}, {1, 1}, {1, -1}};
    //print_grid(grid,width,height);    
    for (int i = 0; i < 4; i++) {
	int dx = directions[i][0];
        int dy = directions[i][1];
        int count = 1;
	int nx = x + dx;
        int ny = y + dy;
        while (nx >= 0 && nx < width && ny >= 0 && ny < height && 
               grid[ny][nx] == player_char) {
            count++;
	    //printf("COUNT INCREMENTED %c %c ", player_char, grid[ny][nx]);
            nx += dx;
            ny += dy;
        }
        
        nx = x - dx;
        ny = y - dy;
        while (nx >= 0 && nx < width && ny >= 0 && ny < height && 
               grid[ny][nx] == player_char) {
            count++;
            nx -= dx;
            ny -= dy;
        }
        
        if (count >= streak_size) {
            return true;
        }
    }
    
    return false;        
}

void send_game_state(player_info player, char **grid, int width, int height, 
                   int filled_count, int success) {
    sm response = {RESULT, success, filled_count};
    smp server_msg = {player.pid, &response};
    
    gu *updates = NULL;
    int idx =0;
    if (filled_count > 0) {
        updates = malloc(filled_count * sizeof(gu));
        
        for (int y = 0; y < height; y++) {
            for (int x = 0; x < width; x++) {
                if (grid[y][x] != '.') {
                    updates[idx].position.x = x;
                    updates[idx].position.y = y;
                    updates[idx].character = grid[y][x];
                    idx++;
                }
            }
        }
    }
    print_output(NULL, &server_msg, updates, idx);
    write(player.fd, &response, sizeof(response));
	    write(player.fd,updates,idx * sizeof(gu));
 
}

mark_result process_mark(player_info player, coordinate position, char **grid, 
                int width, int height, int *filled_count) {
    int x = position.x;
    int y = position.y;
    mark_result result = {0,position};
    
    if (x >= 0 && x < width && y >= 0 && y < height && grid[y][x] == '.') {
        grid[y][x] = player.character;
        (*filled_count)++;
	result.success = 1;
	
    }
    else if (x >= 0 && x < width && y >= 0 && y < height && grid[y][x] != '.') {
       result.success =0;
       
    }
    send_game_state(player, grid, width, height, *filled_count, result.success);

    return result;
}

void cleanup(player_info *players, int player_count, char **grid, int height) {
    for (int i = 0; i < player_count; i++) {
        if (players[i].fd != -1) {
            close(players[i].fd);
        }
        if (players[i].pid != -1) {
            waitpid(players[i].pid, NULL, 0);
        }
    }
    
    if (grid != NULL) {
        for (int i = 0; i < height; i++) {
            free(grid[i]);
        }
        free(grid);
    }
    
    free(players);
}
void print_grid(char **grid, int width, int height) {
    printf("Current Grid State:\n  ");
    for (int x = 0; x < width; x++) {
       if (x<10) {
	    printf(" 0%d", x);
    	}
       else{
	       printf("%d ",x);
       }
    }
    printf("\n");

    for (int y = 0; y < height; y++) {
        if (y<10){
	  printf("0%d",y);
	}
	else{
	printf("%d ", y);
	}
        for (int x = 0; x < width; x++) {
            printf(" %c ", grid[y][x]);
        }
        printf("\n");
    }
    printf("\n");
    fflush(stdout);
}
