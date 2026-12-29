// Whether an NVN buffer can be made over a pool: one answer for every copy of hle_nvn.c (tests/test_nvn_buffer_storage.py).
/* The size is not compared with the pool's: the driver does not (a buffer is an address and a size), and games never look at
   the result. Breath of the Wild makes a 256 KiB buffer over a 144 KiB pool (botw.md); its Switch 2 Edition one of a picture's
   tiled size, 0x1b0000, over the 0x195000 bytes its rows need, and refusing it left the NVNbuffer uninitialised: the next
   GetAddress read garbage (reports 1990 and 1991). */
static int buffer_storage(const pool_t *p,int64_t off,uint64_t size){
 if(!p||p->magic!=MAGIC('P','O','O','L')||off<0||(uint64_t)off>p->size)return 0;
 if(size>p->size-(uint64_t)off){static _Atomic int n;if(atomic_fetch_add(&n,1)<8)LOG("[nvn] buffer of %llu bytes at offset %lld of a %llu-byte pool %p (mem %p, flags %#x): made as asked (the driver does not check)",(unsigned long long)size,(long long)off,(unsigned long long)p->size,(const void *)p,(void *)p->mem,p->flags);}
 return 1;}
