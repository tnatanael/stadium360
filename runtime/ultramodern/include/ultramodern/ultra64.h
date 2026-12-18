#ifndef __ULTRA64_ultramodern_H__
#define __ULTRA64_ultramodern_H__

// Xbox 360 (stadium360): o host é big-endian como o N64, então a rdram fica na ordem do N64 e os campos de 8/16 bits
// abaixo voltam ao layout real da libultra (no PC eles aparecem invertidos por causa da troca de bytes da rdram).
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
#define ULTRA_RDRAM_BIG_ENDIAN 1
#endif
#ifndef RECOMP_BYTE_XOR
#ifdef ULTRA_RDRAM_BIG_ENDIAN
#define RECOMP_BYTE_XOR 0
#define RECOMP_HALF_XOR 0
#else
#define RECOMP_BYTE_XOR 3
#define RECOMP_HALF_XOR 2
#endif
#endif

#include <stdint.h>

#ifdef __GNUC__
#define UNUSED __attribute__((unused))
#define ALIGNED(x) __attribute__((aligned(x)))
#else
#define UNUSED
#define ALIGNED(x)
#endif

typedef int64_t s64;
typedef uint64_t u64;
typedef int32_t s32;
typedef uint32_t u32;
typedef int16_t s16;
typedef uint16_t u16;
typedef int8_t s8;
typedef uint8_t u8;

// TODO allow a compile-time flag to be set to switch between recomp mode and
// fully native mode.
#if 0 // For native compilation
#  define PTR(x) x*
#  define RDRAM_ARG
#  define RDRAM_ARG1
#  define PASS_RDRAM
#  define PASS_RDRAM1
#  define TO_PTR(type, var) var
#  define GET_MEMBER(type, addr, member) (&addr->member)
#  ifdef __cplusplus
#    define NULLPTR nullptr
#  endif
#else
#  define PTR(x) int32_t
#  define RDRAM_ARG uint8_t *rdram, 
#  define RDRAM_ARG1 uint8_t *rdram
#  define PASS_RDRAM rdram, 
#  define PASS_RDRAM1 rdram
#  if defined(__XSDK__)
// Xbox 360: com a máscara da rdram (512 MB reservados), como as macros MEM_*. Sem ela, um ponteiro nulo do jogo virava
// rdram + 0x80000000 = 0xC0000000, a janela da memória física do 360: escrita ali acerta qualquer coisa (o heap).
#    define TO_PTR(type, var) ((type*)(&rdram[((uint32_t)(var) - 0x80000000u) & 0x1FFFFFFFu]))
#  else
#  define TO_PTR(type, var) ((type*)(&rdram[(uint64_t)var - 0xFFFFFFFF80000000]))
#  endif
#  define GET_MEMBER(type, addr, member) (addr + (intptr_t)&(((type*)nullptr)->member))
#  ifdef __cplusplus
#    define NULLPTR (PTR(void))0
#  endif
#endif

#ifndef NULL
#define NULL (PTR(void) 0)
#endif

#define OS_MESG_NOBLOCK     0
#define OS_MESG_BLOCK       1

typedef s32 OSPri;
typedef s32 OSId;

typedef u64	OSTime;

#define OS_EVENT_SW1              0     /* CPU SW1 interrupt */
#define OS_EVENT_SW2              1     /* CPU SW2 interrupt */
#define OS_EVENT_CART             2     /* Cartridge interrupt: used by rmon */
#define OS_EVENT_COUNTER          3     /* Counter int: used by VI/Timer Mgr */
#define OS_EVENT_SP               4     /* SP task done interrupt */
#define OS_EVENT_SI               5     /* SI (controller) interrupt */
#define OS_EVENT_AI               6     /* AI interrupt */
#define OS_EVENT_VI               7     /* VI interrupt: used by VI/Timer Mgr */
#define OS_EVENT_PI               8     /* PI interrupt: used by PI Manager */
#define OS_EVENT_DP               9     /* DP full sync interrupt */
#define OS_EVENT_CPU_BREAK        10    /* CPU breakpoint: used by rmon */
#define OS_EVENT_SP_BREAK         11    /* SP breakpoint:  used by rmon */
#define OS_EVENT_FAULT            12    /* CPU fault event: used by rmon */
#define OS_EVENT_THREADSTATUS     13    /* CPU thread status: used by rmon */
#define OS_EVENT_PRENMI           14    /* Pre NMI interrupt */

#define	M_GFXTASK	1
#define	M_AUDTASK	2
#define	M_VIDTASK	3
#define M_NJPEGTASK 4

/////////////
// Structs //
/////////////

// Threads

typedef struct UltraThreadContext UltraThreadContext;

typedef enum {
    STOPPED,
    QUEUED,
    RUNNING,
    BLOCKED
} OSThreadState;

typedef struct OSThread_t {
    PTR(struct OSThread_t) next; // Next thread in the given queue
    OSPri priority;
    PTR(PTR(struct OSThread_t)) queue; // Queue this thread is in, if any
    uint32_t pad2;
#ifdef ULTRA_RDRAM_BIG_ENDIAN
    uint16_t state;
    uint16_t flags;
#else
    uint16_t flags; // These two are swapped to reflect rdram byteswapping
    uint16_t state;
#endif
    OSId id;
    int32_t pad3;
#if UINTPTR_MAX == 0xFFFFFFFFu
    // Host de 32 bits (Xbox 360): o ponteiro fica no MESMO lugar que no PC (0x20). Sem isto ele cai em 0x1C, o thprof
    // da libultra, que o jogo pode escrever, e a runtime passa a usar um contexto de thread corrompido.
    int32_t pad_host32;
    UltraThreadContext* context;
    int32_t pad_host32_2;
#else
    UltraThreadContext* context; // An actual pointer regardless of platform
#endif
    int32_t sp;
} OSThread;
#ifdef __cplusplus
static_assert(__builtin_offsetof(OSThread, context) == 0x20, "OSThread::context tem de ficar em 0x20, como no PC");
static_assert(__builtin_offsetof(OSThread, sp) == 0x28, "OSThread::sp tem de ficar em 0x28, como no PC");
#endif

typedef u32 OSEvent;
typedef PTR(void) OSMesg;

typedef struct OSMesgQueue {
    PTR(OSThread) blocked_on_recv; /* Linked list of threads blocked on receiving from this queue */
    PTR(OSThread) blocked_on_send; /* Linked list of threads blocked on sending to this queue */ 
    s32 validCount;                /* Number of messages in the queue */
    s32 first;                     /* Index of the first message in the ring buffer */
    s32 msgCount;                  /* Size of message buffer */
    PTR(OSMesg) msg;               /* Pointer to circular buffer to store messages */
} OSMesgQueue;

// RSP

typedef struct {
    u32	type;
    u32	flags;

    PTR(u64) ucode_boot;
    u32	ucode_boot_size;

    PTR(u64) ucode;
    u32	ucode_size;

    PTR(u64) ucode_data;
    u32	ucode_data_size;

    PTR(u64) dram_stack;
    u32	dram_stack_size;

    PTR(u64) output_buff;
    PTR(u64) output_buff_size;

    PTR(u64) data_ptr;
    u32	data_size;

    PTR(u64) yield_data_ptr;
    u32	yield_data_size;
} OSTask_s;

typedef union {
    OSTask_s t;
    int64_t force_structure_alignment;
} OSTask;

// PI

struct OSIoMesgHdr {
#ifdef ULTRA_RDRAM_BIG_ENDIAN
    u16 type;                  /* Message type */
    u8 pri;                    /* Message priority (High or Normal) */
    u8 status;                 /* Return status */
#else
    // These 3 reversed due to endianness
    u8 status;                 /* Return status */
    u8 pri;                    /* Message priority (High or Normal) */
    u16 type;                  /* Message type */
#endif
    PTR(OSMesgQueue) retQueue; /* Return message queue to notify I/O completion */
};

struct OSIoMesg {
    OSIoMesgHdr	hdr;    /* Message header */
    PTR(void) dramAddr;	/* RDRAM buffer address (DMA) */
    u32 devAddr;	    /* Device buffer address (DMA) */
    u32 size;		    /* DMA transfer size in bytes */
    u32 piHandle;	    /* PI device handle */
};

struct OSPiHandle {
    PTR(OSPiHandle_s)    unused;        /* point to next handle on the table */
#ifdef ULTRA_RDRAM_BIG_ENDIAN
    u8                   type;          /* DEVICE_TYPE_BULK for disk */
    u8                   latency;       /* domain latency */
    u8                   pageSize;      /* domain page size */
    u8                   relDuration;   /* domain release duration */
    u8                   pulse;         /* domain pulse width */
    u8                   domain;        /* which domain */
    u16                  padding;       /* struct alignment padding */
#else
    // These four members reversed due to endianness
    u8                   relDuration;   /* domain release duration */
    u8                   pageSize;      /* domain page size */
    u8                   latency;       /* domain latency */
    u8                   type;          /* DEVICE_TYPE_BULK for disk */
    // These three members reversed due to endianness
    u16                  padding;       /* struct alignment padding */
    u8                   domain;        /* which domain */
    u8                   pulse;         /* domain pulse width */
#endif
    u32                  baseAddress;   /* Domain address */
    u32                  speed;         /* for roms only */
    /* The following are "private" elements" */
    u32                  transferInfo[18];  /* for disk only */
};

typedef struct {
    u32	ctrl;
    u32	width;
    u32	burst;
    u32	vSync;
    u32	hSync;
    u32	leap;
    u32	hStart;
    u32	xScale;
    u32	vCurrent;
} OSViCommonRegs;

typedef struct {
    u32	origin;
    u32	yScale;
    u32	vStart;
    u32	vBurst;
    u32	vIntr;
} OSViFieldRegs;

typedef struct {
#ifdef ULTRA_RDRAM_BIG_ENDIAN
    u8 type;
    u8 padding[3];
#else
    u8 padding[3];
    u8 type;
#endif
    OSViCommonRegs comRegs;
    OSViFieldRegs  fldRegs[2];
} OSViMode;

/*
 * Structure for file system
 */
typedef struct {
    int status;
    PTR(OSMesgQueue) queue;
    int channel;
    u8 id[32]; // TODO: funky endianness here
    u8 label[32]; // TODO: funky endianness here
    int version;
    int dir_size;
    int inode_table; /* block location */
    int minode_table; /* mirrioring inode_table */
    int dir_table; /* block location */
    int inode_start_page; /* page # */
#ifdef ULTRA_RDRAM_BIG_ENDIAN
    u8 banks;
    u8 activebank;
    u8 padding[2];
#else
    // Padding and reversed members due to endianness
    u8 padding[2];
    u8 activebank;
    u8 banks;
#endif
} OSPfs;


// Controller

typedef struct {
#ifdef ULTRA_RDRAM_BIG_ENDIAN
    u16 type;                   /* Controller Type */
    u8 status;                 /* Controller status */
    u8 err_no;
#else
    // These three members reversed due to endianness
    u8 err_no;
    u8 status;                 /* Controller status */
    u16 type;                   /* Controller Type */
#endif
} OSContStatus;

typedef struct {
    u16 button;
    s8 stick_x; /* -80 <= stick_x <= 80 */
    s8 stick_y; /* -80 <= stick_y <= 80 */
    u8 err_no;
} OSContPad;


///////////////
// Functions //
///////////////

#ifdef __cplusplus
extern "C" {
#endif // __cplusplus

void osInitialize(void);

typedef void (thread_func_t)(PTR(void));

void osCreateThread(RDRAM_ARG PTR(OSThread) t, OSId id, PTR(thread_func_t) entry, PTR(void) arg, PTR(void) sp, OSPri p);
void osStartThread(RDRAM_ARG PTR(OSThread) t);
void osStopThread(RDRAM_ARG PTR(OSThread) t);
void osDestroyThread(RDRAM_ARG PTR(OSThread) t);
void osYieldThread(RDRAM_ARG1);
void osSetThreadPri(RDRAM_ARG PTR(OSThread) t, OSPri pri);
OSPri osGetThreadPri(RDRAM_ARG PTR(OSThread) thread);
OSId osGetThreadId(RDRAM_ARG PTR(OSThread) t);

void osCreateMesgQueue(RDRAM_ARG PTR(OSMesgQueue), PTR(OSMesg), s32);
s32 osSendMesg(RDRAM_ARG PTR(OSMesgQueue), OSMesg, s32);
s32 osJamMesg(RDRAM_ARG PTR(OSMesgQueue), OSMesg, s32);
s32 osRecvMesg(RDRAM_ARG PTR(OSMesgQueue), PTR(OSMesg), s32);
void osSetEventMesg(RDRAM_ARG OSEvent, PTR(OSMesgQueue), OSMesg);
void osViSetEvent(RDRAM_ARG PTR(OSMesgQueue), OSMesg, u32);
void osViSwapBuffer(RDRAM_ARG PTR(void) frameBufPtr);
void osViSetMode(RDRAM_ARG PTR(OSViMode));
void osViSetSpecialFeatures(uint32_t func);
void osViBlack(uint8_t active);
void osViRepeatLine(uint8_t active);
void osViSetXScale(float scale);
void osViSetYScale(float scale);
PTR(void) osViGetNextFramebuffer();
PTR(void) osViGetCurrentFramebuffer();
u32 osGetCount();
void osSetCount(u32 count);
OSTime osGetTime();
void osSetTime(OSTime t);
int osSetTimer(RDRAM_ARG PTR(OSTimer) timer, OSTime countdown, OSTime interval, PTR(OSMesgQueue) mq, OSMesg msg);
int osStopTimer(RDRAM_ARG PTR(OSTimer) timer);
u32 osVirtualToPhysical(PTR(void) addr);

/* Controller interface */

s32 osContInit(RDRAM_ARG PTR(OSMesgQueue), u8*, PTR(OSContStatus));
s32 osContReset(RDRAM_ARG PTR(OSMesgQueue), PTR(OSContStatus));
s32 osContStartQuery(RDRAM_ARG PTR(OSMesgQueue));
s32 osContStartReadData(RDRAM_ARG PTR(OSMesgQueue));
s32 osContSetCh(RDRAM_ARG u8);
void osContGetQuery(RDRAM_ARG PTR(OSContStatus));
void osContGetReadData(OSContPad *);

/* Rumble PAK interface */

s32 osMotorInit(RDRAM_ARG PTR(OSMesgQueue), PTR(OSPfs), int);
s32 osMotorStop(RDRAM_ARG PTR(OSPfs));
s32 osMotorStart(RDRAM_ARG PTR(OSPfs));
s32 __osMotorAccess(RDRAM_ARG PTR(OSPfs), s32);

#ifdef __cplusplus
} // extern "C"
#endif

#endif
