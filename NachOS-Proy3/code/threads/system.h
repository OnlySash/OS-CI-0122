// system.h 
//	All global variables used in Nachos are defined here.
//
// Copyright (c) 1992-1993 The Regents of the University of California.
// All rights reserved.  See copyright.h for copyright notice and limitation 
// of liability and disclaimer of warranty provisions.
//
// Copyright (c) -2026 Universidad de Costa Rica

#ifndef SYSTEM_H
#define SYSTEM_H

#include "copyright.h"
#include "utility.h"
#include "thread.h"
#include "scheduler.h"
#include "interrupt.h"
#include "stats.h"
#include "timer.h"

// Initialization and cleanup routines
extern void Initialize(int argc, char **argv); 	// Initialization,
						// called before anything else
extern void Cleanup();				// Cleanup, called when
						// Nachos is done.

extern Thread *currentThread;			// the thread holding the CPU
extern Thread *threadToBeDestroyed;  		// the thread that just finished
extern Scheduler *scheduler;			// the ready list
extern Interrupt *interrupt;			// interrupt status
extern Statistics *stats;			// performance metrics
extern Timer *timer;				// the hardware alarm clock

#ifdef USER_PROGRAM
#include "machine.h"
extern Machine* machine;	// user program memory and registers

#include "synch.h"
#define MAX_PROCESS 32

struct EntranceProcess {
    bool used;
    int status;
    Semaphore *finished;
};
extern EntranceProcess tableProcess[MAX_PROCESS];

#ifdef VM
class AddrSpace;

struct EntradaMarco {            // quién usa cada marco físico
    AddrSpace *dueno;            // NULL si el marco está libre
    int vpn;                     // página virtual que contiene
};

#define NOMBRE_SWAP "SWAP"
#define PAGINAS_SWAP 1024        // capacidad del swap, en páginas

extern EntradaMarco tabla_marcos[NumPhysPages];
extern int reloj_marcos;         // manecilla del reloj de marcos
extern BitMap *bitmap_swap;      // posiciones libres del swap
extern OpenFile *archivo_swap;   // archivo de swap
extern int fallos_tlb;
extern int swap_pos_max;
class Lock;
extern Lock *cerrojo_vm;

#endif

#endif

#ifdef FILESYS_NEEDED 		// FILESYS or FILESYS_STUB 
#include "filesys.h"
extern FileSystem  *fileSystem;
#endif

#ifdef FILESYS
#include "synchdisk.h"
extern SynchDisk   *synchDisk;
#endif

#ifdef NETWORK
#include "post.h"
extern PostOffice* postOffice;
#endif

#endif // SYSTEM_H
