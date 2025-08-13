#include<iostream>
#include<pthread.h>

enum ItemType { AAA, BBB, CCC };

class Store {
    public:
    int cap[3];
     int avail[3];
     int maxOrders;
     int waitingOrders;
     int cansupply[3] = {0,0,0};

     pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
     pthread_cond_t buyer = PTHREAD_COND_INITIALIZER;
     pthread_cond_t supplier = PTHREAD_COND_INITIALIZER;
    
     pthread_cond_t canenter = PTHREAD_COND_INITIALIZER;
     pthread_cond_t maysupply[3] = {PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER};
     Store() {
         waitingOrders = 0;
     }
 };

 void lock(pthread_mutex_t *lockvar) {
     pthread_mutex_lock(lockvar);
 }


 void unlock(pthread_mutex_t *lockvar) {
     pthread_mutex_unlock(lockvar);
 }

 void wait(pthread_cond_t *a, pthread_mutex_t *b){
     pthread_cond_wait(a, b);
 }

 void broadcast(pthread_cond_t *a){
     pthread_cond_broadcast(a);
 }
 /* You can define any global variable
    function and class definition here.
    Programs will first call initStore() then
    all other functions
*/
Store store;
 void initStore(int cA, int cB, int cC, int mO) {
     lock(&store.mutex);
     store.cap[AAA] = cA;
     store.cap[BBB] = cB;
     store.cap[CCC] = cC;
     store.maxOrders = mO;
     store.avail[AAA] = cA;
     store.avail[BBB] = cB;
     store.avail[CCC] = cC;
     unlock(&store.mutex);
 }

 void buy(int aA, int aB, int aC) {
     lock(&store.mutex);
   //  if(aA> store.cap[AAA] || aB > store.cap[BBB] || aC > store.cap[CCC]){
        // unlock(&store.mutex);
       //  return;
     //}
        
     while(store.avail[AAA] < aA || store.avail[BBB] < aB || store.avail[CCC] < aC){    
       // if(store.waitingOrders >= store.maxOrders) {
          
      //      unlock(&store.mutex); 
            
    //        wait(&store.canenter, &store.mutex);
  //          lock(&store.mutex);
//        }
       
        store.waitingOrders++;
        wait(&store.buyer,&store.mutex);
        store.waitingOrders--;
       // printf("Waiting Orders: %d\n",store.waitingOrders); 
        //broadcast(&store.canenter);
        
       // if((store.avail[AAA] < aA || store.avail[BBB] < aB || store.avail[CCC] < aC) && store.waitingOrders >= store.maxOrders){    
         //   unlock(&store.mutex);
           // return;
       // }
     }
    // printf("before purchase: %d %d %d \n",store.avail[AAA],store.avail[BBB],store.avail[CCC]);

     store.avail[AAA] -= aA;
     store.avail[BBB] -= aB;
     store.avail[CCC] -= aC;
     //printf("after purchase: %d %d %d \n", store.avail[AAA], store.avail[BBB],store.avail[CCC]);

     broadcast(&store.supplier);
     unlock(&store.mutex);
 }
 void maysupply(int itype, int n) {
     lock(&store.mutex);
     while(store.avail[itype] +store.cansupply[itype]+ n > store.cap[itype]){
         //unlock(&store.mutex);
         wait(&store.supplier,&store.mutex);
         //lock(&store.mutex);
     }
     store.cansupply[itype] += n;
     unlock(&store.mutex);

 }
void supply(int itype, int n){
    lock(&store.mutex);
    store.cansupply[itype]-=n;
    store.avail[itype] += n;
    broadcast(&store.buyer);
    unlock(&store.mutex);
}
void monitorStore(int c[3], int a[3]){
    lock(&store.mutex);
    for(int i =0;i<3;i++){
        c[i] = store.cap[i];
        a[i] = store.avail[i];
    }
    unlock(&store.mutex);
}
