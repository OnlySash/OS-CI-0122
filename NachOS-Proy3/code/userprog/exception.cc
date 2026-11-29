// exception.cc 
//	Entry point into the Nachos kernel from user programs.
//	There are two kinds of things that can cause control to
//	transfer back to here from user code:
//
//	syscall -- The user code explicitly requests to call a procedure
//	in the Nachos kernel.  Right now, the only function we support is
//	"Halt".
//
//	exceptions -- The user code does something that the CPU can't handle.
//	For instance, accessing memory that doesn't exist, arithmetic errors,
//	etc.  
//
//	Interrupts (which can also cause control to transfer from user
//	code into the Nachos kernel) are handled elsewhere.
//
// For now, this only handles the Halt() system call.
// Everything else core dumps.
//
// Copyright (c) 1992-1993 The Regents of the University of California.
// All rights reserved.  See copyright.h for copyright notice and limitation 
// of liability and disclaimer of warranty provisions.
//
// Copyright (c) -2026 Universidad de Costa Rica


#include "copyright.h"
#include "system.h"
#include "syscall.h"

#include <unistd.h>
#include <stdio.h>
#include <string.h>

#define SC_NachOS	015177

#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/ipc.h>
#include <sys/msg.h>

//Limitar el numero de intentos en lectura o escritura de memoria
#define INTENTOS_MEM 3   

static bool leer_mem(int direccion, int tamano, int *valor)
{
    for (int i = 0; i < INTENTOS_MEM; i++)
        if (machine->ReadMem(direccion, tamano, valor))
            return true;
    return false;
}

static bool escribir_mem(int direccion, int tamano, int valor)
{
    for (int i = 0; i < INTENTOS_MEM; i++)
        if (machine->WriteMem(direccion, tamano, valor))
            return true;
    return false;
}

// Sin esto el programa repite el mismo syscall para siempre
static void runPC()
{
    machine->WriteRegister(PrevPCReg, machine->ReadRegister(PCReg));
    machine->WriteRegister(PCReg, machine->ReadRegister(NextPCReg));
    machine->WriteRegister(NextPCReg, machine->ReadRegister(NextPCReg) + 4);
}

// Con paginación hay que traducir cada byte con ReadMem/WriteMem
static bool copyCharUser(int direccion, char *destino, int maximo)
{
    int valor;
    for (int i = 0; i < maximo - 1; i++) {
        if (!leer_mem(direccion + i, 1, &valor))
            return false;
        destino[i] = (char)valor;
        if (destino[i] == '\0')
            return true;
    }
    destino[maximo - 1] = '\0';
    return true;
}

static bool copyFromUser(int direccion, char *destino, int cantidad)
{
    int valor;
    for (int i = 0; i < cantidad; i++) {
        if (!leer_mem(direccion + i, 1, &valor))
            return false;
        destino[i] = (char)valor;
    }
    return true;
}

static bool copyToUser (int direccion, const char *origen, int cantidad)
{
    for (int i = 0; i < cantidad; i++)
        if (!escribir_mem(direccion + i, 1, (int)(unsigned char)origen[i]))
            return false;
    return true;
}

// pid 0 is free
static int reserve_pid()
{
    for (int i = 1; i < MAX_PROCESS; i++) {
        if (!tableProcess[i].used) {
            tableProcess[i].used = true;
            tableProcess[i].status = 0;
            tableProcess[i].finished = new Semaphore("fin process", 0);
            return i;
        }
    }
    return -1;
}

static void excecProcess(void *arg)
{
    currentThread->space->InitRegisters();
    currentThread->space->RestoreState();
    machine->Run();
}

struct DataThread {
    int pc;
    int sp;
};

static void excecThreadUser(void *arg)
{
    DataThread *data = (DataThread *)arg;

    for (int i = 0; i < NumTotalRegs; i++)
        machine->WriteRegister(i, 0);
    machine->WriteRegister(PCReg, data->pc);
    machine->WriteRegister(NextPCReg, data->pc + 4);
    machine->WriteRegister(StackReg, data->sp);
    machine->WriteRegister(RetAddrReg, 8);   // ver nota abajo
    delete data;

    currentThread->space->RestoreState();
    machine->Run();
}

/*
 *  System call interface: Halt()
 */
void NachOS_Halt() {		// System call 0

	DEBUG('a', "Shutdown, initiated by user program.\n");
   	interrupt->Halt();

}


/*
 *  System call interface: void Exit( int )
 */
void NachOS_Exit() {		// System call 1
    int estatus = machine->ReadRegister(4);
    DEBUG('e', "Exit status: %d\n", estatus);
    int pid = currentThread->pid;

    if (pid > 0 && pid < MAX_PROCESS && tableProcess[pid].used) {
        tableProcess[pid].status = estatus;
        tableProcess[pid].finished->V();
    }
   currentThread->Finish();

}


/*
 *  System call interface: SpaceId Exec( char * )
 */
void NachOS_Exec() {		// System call 2
   char name[128];
    int pid = -1;

    if (copyCharUser(machine->ReadRegister(4), name, sizeof(name))) {
        OpenFile *excec = fileSystem->Open(name);
        if (excec != NULL) {
            pid = reserve_pid();
            if (pid != -1) {
                char *nameThread = new char[16];
                strcpy(nameThread, "thread");
                Thread *thread = new Thread(nameThread);
                thread->pid = pid;
                thread->space = new AddrSpace(excec);
                thread->Fork(excecProcess, NULL);
            }
#ifdef VM
            if (pid == -1) delete excec;   // si hubo proceso, lo cierra el AddrSpace
#else
            delete excec;
#endif
        }
    }
    machine->WriteRegister(2, pid);
}


/*
 *  System call interface: int Join( SpaceId )
 */
void NachOS_Join() {		// System call 3
   int pid = machine->ReadRegister(4);
   int estatus = -1;

    if (pid > 0 && pid < MAX_PROCESS && tableProcess[pid].used) {
        tableProcess[pid].finished->P();
        estatus = tableProcess[pid].status;
        delete tableProcess[pid].finished;
        tableProcess[pid].used = false;
    }
    machine->WriteRegister(2, estatus);
}


/*
 *  System call interface: void Create( char * )
 */
void NachOS_Create() {		// System call 4
    char name[128];
    if (copyCharUser(machine->ReadRegister(4), name, sizeof(name)))
        fileSystem->Create(name, 0);
}


/*
 *  System call interface: OpenFileId Open( char * )
 */
void NachOS_Open() {		// System call 5
    char name[128];
    int fd = -1;

    if (copyCharUser(machine->ReadRegister(4), name, sizeof(name))) {
        OpenFile *file = fileSystem->Open(name);
        if (file != NULL) {
            TableFiles *t = currentThread->space->table;
            for (int i = 3; i < MAX_FILES && fd == -1; i++) {
                if (!t->used[i]) {
                    t->used[i] = true;
                    t->file[i] = file;
                    fd = i;
                }
            }
            if (fd == -1)
                delete file;      // tabla llena
        }
    }
    machine->WriteRegister(2, fd);
}


/*
 *  System call interface: OpenFileId Write( char *, int, OpenFileId )
 */
void NachOS_Write() {		// System call 6
    int address = machine->ReadRegister(4);
    int size = machine->ReadRegister(5);
    int fd = machine->ReadRegister(6);
    int written = -1;
    TableFiles *t = currentThread->space->table;

    if (size > 0 && fd >= 0 && fd < MAX_FILES && t->used[fd]) {
        char *buffer = new char[size];
        if (copyFromUser(address, buffer, size)) {
            if (fd == ConsoleOutput || fd == ConsoleError) {
                fwrite(buffer, 1, size, stdout);
                fflush(stdout);
                written = size;
            } else if (fd != ConsoleInput) {
                written = t->file[fd]->Write(buffer, size);
            }
        }
        delete [] buffer;
    }
    machine->WriteRegister(2, written);
}


/*
 *  System call interface: OpenFileId Read( char *, int, OpenFileId )
 */
void NachOS_Read() {		// System call 7
    int address = machine->ReadRegister(4);
    int size = machine->ReadRegister(5);
    int fd = machine->ReadRegister(6);
    int read = -1;
    TableFiles *t = currentThread->space->table;

    if (size > 0 && fd >= 0 && fd < MAX_FILES && t->used[fd]) {
        char *buffer = new char[size];
        if (fd == ConsoleInput)
            read = ::read(0, buffer, size);
        else if (fd > ConsoleError)
            read = t->file[fd]->Read(buffer, size);

        if (read > 0 && !copyToUser(address, buffer, read))
            read = -1;
        delete [] buffer;
    }
    machine->WriteRegister(2, read);
}


/*
 *  System call interface: void Close( OpenFileId )
 */
void NachOS_Close() {		// System call 8
   int fd = machine->ReadRegister(4);
    TableFiles *t = currentThread->space->table;

    if (fd > ConsoleError && fd < MAX_FILES && t->used[fd]) {
        delete t->file[fd];
        t->file[fd] = NULL;
        t->used[fd] = false;
    }
}


/*
 *  System call interface: void Fork( void (*func)() )
 */
void NachOS_Fork() {		// System call 9
   char *nameThread = new char[16];
   strcpy(nameThread, "thread");

   Thread *thread = new Thread(nameThread);
   thread->space = currentThread->space;
   thread->space->references++;

   DataThread *data = new DataThread;
   data->pc = machine->ReadRegister(4);
   data->sp = thread->space->newStack();

   thread->Fork(excecThreadUser, data);
}


/*
 *  System call interface: void Yield()
 */
void NachOS_Yield() {		// System call 10
   currentThread->Yield();
}


/*
 *  System call interface: Sem_t SemCreate( int )
 */
void NachOS_SemCreate() {		// System call 11
}


/*
 *  System call interface: int SemDestroy( Sem_t )
 */
void NachOS_SemDestroy() {		// System call 12
}


/*
 *  System call interface: int SemSignal( Sem_t )
 */
void NachOS_SemSignal() {		// System call 13
}


/*
 *  System call interface: int SemWait( Sem_t )
 */
void NachOS_SemWait() {		// System call 14
}


/*
 *  System call interface: Lock_t LockCreate( int )
 */
void NachOS_LockCreate() {		// System call 15
}


/*
 *  System call interface: int LockDestroy( Lock_t )
 */
void NachOS_LockDestroy() {		// System call 16
}


/*
 *  System call interface: int LockAcquire( Lock_t )
 */
void NachOS_LockAcquire() {		// System call 17
}


/*
 *  System call interface: int LockRelease( Lock_t )
 */
void NachOS_LockRelease() {		// System call 18
}


/*
 *  System call interface: Cond_t LockCreate( int )
 */
void NachOS_CondCreate() {		// System call 19
}


/*
 *  System call interface: int CondDestroy( Cond_t )
 */
void NachOS_CondDestroy() {		// System call 20
}


/*
 *  System call interface: int CondSignal( Cond_t )
 */
void NachOS_CondSignal() {		// System call 21
}


/*
 *  System call interface: int CondWait( Cond_t )
 */
void NachOS_CondWait() {		// System call 22
}


/*
 *  System call interface: int CondBroadcast( Cond_t )
 */
void NachOS_CondBroadcast() {		// System call 23
}


/*
 *  System call interface: Socket_t Socket( int, int )
 */
void NachOS_Socket() {			// System call 30
}


/*
 *  System call interface: Socket_t Connect( char *, int )
 */
void NachOS_Connect() {		// System call 31
}


/*
 *  System call interface: int Bind( Socket_t, int )
 */
void NachOS_Bind() {		// System call 32
}


/*
 *  System call interface: int Listen( Socket_t, int )
 */
void NachOS_Listen() {		// System call 33
}


/*
 *  System call interface: int Accept( Socket_t )
 */
void NachOS_Accept() {		// System call 34
}


/*
 *  System call interface: int Shutdown( Socket_t, int )
 */
void NachOS_Shutdown() {	// System call 25
}

void NachOS_MsgGet() {
    machine->WriteRegister(2, msgget((key_t)machine->ReadRegister(4),
                                     machine->ReadRegister(5)));
}

void NachOS_MsgCtl() {
    int resultado = -1;
    if (machine->ReadRegister(6) == 0)      // solo IPC_RMID (sin buffer)
        resultado = msgctl(machine->ReadRegister(4), machine->ReadRegister(5), NULL);
    machine->WriteRegister(2, resultado);
}

void NachOS_MsgSend() {
    int id = machine->ReadRegister(4);
    int direccion = machine->ReadRegister(5);
    int tamano = machine->ReadRegister(6);
    int flags = machine->ReadRegister(7);
    int resultado = -1, tipo;

    char *buffer = new char[sizeof(long) + tamano];
    if (leer_mem(direccion, 4, &tipo) &&
        copyFromUser(direccion + 4, buffer + sizeof(long), tamano)) {
        *(long *)buffer = tipo;
        resultado = msgsnd(id, buffer, tamano, flags);
    }
    delete [] buffer;
    machine->WriteRegister(2, resultado);
}

void NachOS_MsgRecv() {
    int id = machine->ReadRegister(4);
    int direccion = machine->ReadRegister(5);
    int tamano = machine->ReadRegister(6);
    long tipo_pedido = (int)machine->ReadRegister(7);
    int flags = 0, resultado = -1;

    leer_mem(machine->ReadRegister(StackReg) + 16, 4, &flags);

    char *buffer = new char[sizeof(long) + tamano];
    int n = msgrcv(id, buffer, tamano, tipo_pedido, flags);
    if (n >= 0 && escribir_mem(direccion, 4, (int)*(long *)buffer) &&
        copyToUser(direccion + 4, buffer + sizeof(long), n))
        resultado = n;
    delete [] buffer;
    machine->WriteRegister(2, resultado);
}


//----------------------------------------------------------------------
// ExceptionHandler
// 	Entry point into the Nachos kernel.  Called when a user program
//	is executing, and either does a syscall, or generates an addressing
//	or arithmetic exception.
//
// 	For system calls, the following is the calling convention:
//
// 	system call code -- r2
//		arg1 -- r4
//		arg2 -- r5
//		arg3 -- r6
//		arg4 -- r7
//
//	The result of the system call, if any, must be put back into r2. 
//
// And don't forget to increment the pc before returning. (Or else you'll
// loop making the same system call forever!
//
//	"which" is the kind of exception.  The list of possible exceptions 
//	are in machine.h.
//----------------------------------------------------------------------

void
ExceptionHandler(ExceptionType which)
{
    //int type = machine->ReadRegister(2);
    int numero_syscall = machine->ReadRegister(2);
    // test/ suma SC_User; los .lab usan el número plano
    int type = (numero_syscall >= SC_User) ? numero_syscall - SC_User
                                            : numero_syscall;

    switch ( which ) {

       case SyscallException:
          switch ( type ) {
             case SC_Halt:		// System call # 0
                NachOS_Halt();
                break;
             case SC_Exit:		// System call # 1
                NachOS_Exit();
                break;
             case SC_Exec:		// System call # 2
                NachOS_Exec();
                break;
             case SC_Join:		// System call # 3
                NachOS_Join();
                break;

             case SC_Create:		// System call # 4
                NachOS_Create();
                break;
             case SC_Open:		// System call # 5
                NachOS_Open();
                break;
             case SC_Read:		// System call # 6
                NachOS_Read();
                break;
             case SC_Write:		// System call # 7
                NachOS_Write();
                break;
             case SC_Close:		// System call # 8
                NachOS_Close();
                break;

             case SC_Fork:		// System call # 9
                NachOS_Fork();
                break;
             case SC_Yield:		// System call # 10
                NachOS_Yield();
                break;

             case SC_SemCreate:         // System call # 11
                NachOS_SemCreate();
                break;
             case SC_SemDestroy:        // System call # 12
                NachOS_SemDestroy();
                break;
             case SC_SemSignal:         // System call # 13
                NachOS_SemSignal();
                break;
             case SC_SemWait:           // System call # 14
                NachOS_SemWait();
                break;

             case SC_LckCreate:         // System call # 15
                NachOS_LockCreate();
                break;
             case SC_LckDestroy:        // System call # 16
                NachOS_LockDestroy();
                break;
             case SC_LckAcquire:         // System call # 17
                NachOS_LockAcquire();
                break;
             case SC_LckRelease:           // System call # 18
                NachOS_LockRelease();
                break;

             case SC_CondCreate:         // System call # 19
                NachOS_CondCreate();
                break;
             case SC_CondDestroy:        // System call # 20
                NachOS_CondDestroy();
                break;
             case SC_CondSignal:         // System call # 21
                NachOS_CondSignal();
                break;
             case SC_CondWait:           // System call # 22
                NachOS_CondWait();
                break;
             case SC_CondBroadcast:           // System call # 23
                NachOS_CondBroadcast();
                break;

             case SC_Socket:	// System call # 30
		NachOS_Socket();
               break;
             case SC_Connect:	// System call # 31
		NachOS_Connect();
               break;
             case SC_Bind:	// System call # 32
		NachOS_Bind();
               break;
             case SC_Listen:	// System call # 33
		NachOS_Listen();
               break;
             case SC_Accept:	// System call # 32
		NachOS_Accept();
               break;
             case SC_Shutdown:	// System call # 33
		NachOS_Shutdown();
               break;
                case SC_MsgGet:	// System call # 100
                    NachOS_MsgGet();
                    break;
                case SC_MsgCtl:	// System call # 101
                    NachOS_MsgCtl();
                    break;
                case SC_MsgSend:	// System call # 103
                    NachOS_MsgSend();
                    break;
                case SC_MsgRecv:	// System call # 102
                    NachOS_MsgRecv();
                    break;  
                    

             default:
                printf("NachOS version: %d-%d\n", (SC_User + SC_NachOS)/10, (SC_Base + SC_NachOS)%10 );
                printf("Unexpected syscall exception %d\n", type );
                ASSERT( false );
                break;
          }
          break;

       case PageFaultException: {
#ifdef VM
        fallos_tlb++;
        int direccion_fallida = machine->ReadRegister(BadVAddrReg);
        currentThread->space->atender_falta_pagina(
            (unsigned int) direccion_fallida / PageSize);
        return;        // sin runPC(): la instrucción se repite
#else
          break;
#endif
       }

       case ReadOnlyException:
          printf( "Read Only exception (%d)\n", which );
          ASSERT( false );
          break;

       case BusErrorException:
          printf( "Bus error exception (%d)\n", which );
          ASSERT( false );
          break;

       case AddressErrorException:
          printf( "Address error exception (%d)\n", which );
          ASSERT( false );
          break;

       case OverflowException:
          printf( "Overflow exception (%d)\n", which );
          ASSERT( false );
          break;

       case IllegalInstrException:
          printf( "Ilegal instruction exception (%d)\n", which );
          ASSERT( false );
          break;

       default:
          printf( "Unexpected exception %d\n", which );
          ASSERT( false );
          break;
    }
    runPC();
}
