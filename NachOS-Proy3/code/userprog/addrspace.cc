// addrspace.cc 
//	Routines to manage address spaces (executing user programs).
//
//	In order to run a user program, you must:
//
//	1. link with the -N -T 0 option 
//	2. run coff2noff to convert the object file to Nachos format
//		(Nachos object code format is essentially just a simpler
//		version of the UNIX executable object code format)
//	3. load the NOFF file into the Nachos file system
//		(if you haven't implemented the file system yet, you
//		don't need to do this last step)
//
// Copyright (c) 1992-1993 The Regents of the University of California.
// All rights reserved.  See copyright.h for copyright notice and limitation 
// of liability and disclaimer of warranty provisions.
//
// Copyright (c) -2026 Universidad de Costa Rica

#include "copyright.h"
#include "system.h"
#include "synch.h"
#include "addrspace.h"
// "noff.h" ya lo incluye addrspace.h. Si noff.h tiene guardas de inclusión
// (#ifndef NOFF_H) se puede volver a incluir sin problema; si no, dejarlo fuera.
#include "machine.h"

#ifdef VM
struct guarda_cerrojo_vm {
    guarda_cerrojo_vm()  { cerrojo_vm->Acquire(); }
    ~guarda_cerrojo_vm() { cerrojo_vm->Release(); }
};
#endif

//----------------------------------------------------------------------
// SwapHeader
// 	Do little endian to big endian conversion on the bytes in the 
//	object file header, in case the file was generated on a little
//	endian machine, and we're now running on a big endian machine.
//----------------------------------------------------------------------

static void 
SwapHeader (NoffHeader *noffH)
{
	noffH->noffMagic = WordToHost(noffH->noffMagic);
	noffH->code.size = WordToHost(noffH->code.size);
	noffH->code.virtualAddr = WordToHost(noffH->code.virtualAddr);
	noffH->code.inFileAddr = WordToHost(noffH->code.inFileAddr);
	noffH->initData.size = WordToHost(noffH->initData.size);
	noffH->initData.virtualAddr = WordToHost(noffH->initData.virtualAddr);
	noffH->initData.inFileAddr = WordToHost(noffH->initData.inFileAddr);
	noffH->uninitData.size = WordToHost(noffH->uninitData.size);
	noffH->uninitData.virtualAddr = WordToHost(noffH->uninitData.virtualAddr);
	noffH->uninitData.inFileAddr = WordToHost(noffH->uninitData.inFileAddr);
}

void AddrSpace::charge_segment(OpenFile *executable, int virtual_addr,
                                int size, int in_file_addr)
{
    int charged = 0;
    while (charged < size) {
        int vaddr = virtual_addr + charged;
        int page = vaddr / PageSize;
        int offset = vaddr % PageSize;
        int waste_page = PageSize - offset;
        int waste_segment = size - charged;
        int piece = (waste_page < waste_segment) ? waste_page : waste_segment;

        int addr_phys = pageTable[page].physicalPage * PageSize + offset;
        executable->ReadAt(&(machine->mainMemory[addr_phys]),
                           piece, in_file_addr + charged);
        charged += piece;
    }
}

//----------------------------------------------------------------------
// AddrSpace::AddrSpace
// 	Create an address space to run a user program.
//
//	Sin VM: carga el programa completo en memoria (comportamiento anterior).
//	Con VM: NO carga nada; deja todas las páginas inválidas y guarda el
//	ejecutable y su encabezado para cargar cada página cuando falte.
//----------------------------------------------------------------------

AddrSpace::AddrSpace(OpenFile *executable)
{
    NoffHeader noffH;
    unsigned int i, size;

    executable->ReadAt((char *)&noffH, sizeof(noffH), 0);
    if ((noffH.noffMagic != NOFFMAGIC) && 
		(WordToHost(noffH.noffMagic) == NOFFMAGIC))
    	SwapHeader(&noffH);
    ASSERT(noffH.noffMagic == NOFFMAGIC);

// how big is address space?
    size = noffH.code.size + noffH.initData.size + noffH.uninitData.size 
			+ UserStackSize;	// we need to increase the size
						// to leave room for the stack
    numPages = divRoundUp(size, PageSize);
    table = new TableFiles;

    pos_swap = new int[numPages];
    for (i = 0; i < numPages; i++)
        pos_swap[i] = -1;

    references = 1;
    size = numPages * PageSize;

    DEBUG('a', "Initializing address space, num pages %d, size %d\n", 
					numPages, size);

#ifdef VM
    // Memoria virtual: ninguna página se carga ahora.
    noff_header = noffH;
    archivo_ejecutable = executable;    // lo cierra el destructor

    pageTable = new TranslationEntry[numPages];
    for (i = 0; i < numPages; i++) {
        pageTable[i].virtualPage = i;
        pageTable[i].physicalPage = -1;     // todavía sin marco
        pageTable[i].valid = false;         // inválida => provocará PageFault
        pageTable[i].use = false;
        pageTable[i].dirty = false;
        pageTable[i].readOnly = false;
    }
#else
    ASSERT(numPages <= (unsigned int)machine->bitmap_marc->NumClear());		// check we're not trying
						// to run anything too big at least until we have virtual memory

// first, set up the translation 
    pageTable = new TranslationEntry[numPages];
    for (i = 0; i < numPages; i++) {
        int marc = machine->bitmap_marc->Find();
        ASSERT(marc != -1);
	    pageTable[i].virtualPage = i;	// for now, virtual page # = phys page #
	    pageTable[i].physicalPage = marc;
	    pageTable[i].valid = true;
	    pageTable[i].use = false;
	    pageTable[i].dirty = false;
	    pageTable[i].readOnly = false;  // if the code segment was entirely on 
					// a separate page, we could set its pages to be read-only
        bzero(&(machine->mainMemory[marc * PageSize]), PageSize);
    }

// then, copy in the code and data segments into memory
    if (noffH.code.size > 0) {
        charge_segment(executable, noffH.code.virtualAddr,noffH.code.size, noffH.code.inFileAddr);
    }
    if (noffH.initData.size > 0) {
        charge_segment(executable, noffH.initData.virtualAddr,noffH.initData.size, noffH.initData.inFileAddr);
    }
#endif
}

//----------------------------------------------------------------------
// AddrSpace::~AddrSpace
// 	Libera los marcos del proceso (solo los que realmente tiene con VM)
//	y, con VM, cierra el ejecutable.
//----------------------------------------------------------------------

AddrSpace::~AddrSpace()
{
#ifdef VM
    guarda_cerrojo_vm guarda;
#endif
        if (machine != NULL && machine->bitmap_marc != NULL) {
        for (unsigned int i = 0; i < numPages; i++) {
#ifdef VM
            if (pageTable[i].valid) {       // solo las páginas que están en un marco
                int marco = pageTable[i].physicalPage;
                machine->bitmap_marc->Clear(marco);
                tabla_marcos[marco].dueno = NULL;
                tabla_marcos[marco].vpn = -1;
            }
            if (bitmap_swap != NULL && pos_swap[i] != -1)
                bitmap_swap->Clear(pos_swap[i]);
#else
            machine->bitmap_marc->Clear(pageTable[i].physicalPage);
#endif
        }
    }
    for (int i = 3; i < MAX_FILES; i++)
        if (table->used[i])
            delete table->file[i];
    delete table;
    delete [] this->pageTable;
#ifdef VM
    delete archivo_ejecutable;
    delete [] pos_swap;
#endif
}

//----------------------------------------------------------------------
// AddrSpace::InitRegisters
// 	Set the initial values for the user-level register set.
//----------------------------------------------------------------------

void
AddrSpace::InitRegisters()
{
    int i;

    for (i = 0; i < NumTotalRegs; i++)
	machine->WriteRegister(i, 0);

    // Initial program counter -- must be location of "Start"
    machine->WriteRegister(PCReg, 0);	

    // Need to also tell MIPS where next instruction is, because
    // of branch delay possibility
    machine->WriteRegister(NextPCReg, 4);

   // Set the stack register to the end of the address space, where we
   // allocated the stack; but subtract off a bit, to make sure we don't
   // accidentally reference off the end!
    machine->WriteRegister(StackReg, numPages * PageSize - 16);
    DEBUG('a', "Initializing stack register to %d\n", numPages * PageSize - 16);
}

//----------------------------------------------------------------------
// AddrSpace::newStack
// 	Agrega la pila de un hilo nuevo (PAGES_STACK_THREAD páginas).
//	Con VM las páginas nuevas quedan inválidas (se cargan en ceros al
//	primer acceso) y NO se toca machine->pageTable (debe seguir en NULL).
//----------------------------------------------------------------------

int AddrSpace::newStack()
{
    unsigned int news = PAGES_STACK_THREAD;
#ifndef VM
    ASSERT(news <= (unsigned int)machine->bitmap_marc->NumClear());
#endif

    TranslationEntry *newTable = new TranslationEntry[numPages + news];
    for (unsigned int i = 0; i < numPages; i++)
        newTable[i] = pageTable[i];

    for (unsigned int i = numPages; i < numPages + news; i++) {
        newTable[i].virtualPage = i;
        newTable[i].use = false;
        newTable[i].dirty = false;
        newTable[i].readOnly = false;
#ifdef VM
        newTable[i].physicalPage = -1;
        newTable[i].valid = false;
#else
        int marc = machine->bitmap_marc->Find();
        newTable[i].physicalPage = marc;
        newTable[i].valid = true;
        bzero(&(machine->mainMemory[marc * PageSize]), PageSize);
#endif
    }

    delete [] pageTable;
    pageTable = newTable;

#ifdef VM
    int *nuevo_swap = new int[numPages + news];
    for (unsigned int i = 0; i < numPages; i++)
        nuevo_swap[i] = pos_swap[i];
    for (unsigned int i = numPages; i < numPages + news; i++)
        nuevo_swap[i] = -1;
    delete [] pos_swap;
    pos_swap = nuevo_swap;
#endif

    numPages += news;
#ifndef VM
    machine->pageTable = pageTable;     
    machine->pageTableSize = numPages;
#endif

    return numPages * PageSize - 16;
}

//----------------------------------------------------------------------
// AddrSpace::SaveState
// 	Con VM: antes de salir de la CPU, copia use/dirty de la TLB a la
//	tabla de páginas de este proceso y vacía la TLB.
//----------------------------------------------------------------------

void AddrSpace::SaveState() 
{
#ifdef VM
    vaciar_tlb(true);
#endif
}

//----------------------------------------------------------------------
// AddrSpace::RestoreState
// 	Sin VM: le dice a la máquina dónde está la tabla de páginas.
//	Con VM: machine->pageTable debe seguir en NULL (Translate exige
//	tlb XOR pageTable) y la TLB se deja vacía porque no distingue procesos.
//----------------------------------------------------------------------

void AddrSpace::RestoreState() 
{
#ifdef VM
    vaciar_tlb(false);      // las entradas son de otro proceso: no copiar bits aquí
#else
    machine->pageTable = pageTable;
    machine->pageTableSize = numPages;
#endif
}

#ifdef VM
//======================================================================
//  MEMORIA VIRTUAL
//======================================================================

// Puntero para la TLB
static int siguiente_victima_tlb = 0;

//----------------------------------------------------------------------
// AddrSpace::vaciar_tlb
// 	Invalida todas las entradas de la TLB. Si "guardar_bits" es true, antes
//	copia use/dirty de cada entrada válida a la tabla de páginas (solo es
//	correcto si las entradas pertenecen a ESTE espacio de direcciones).
//----------------------------------------------------------------------

void AddrSpace::vaciar_tlb(bool guardar_bits)
{
    ASSERT(machine->tlb != NULL);       // VM necesita compilar con USE_TLB
    for (int i = 0; i < TLBSize; i++) {
        if (guardar_bits && machine->tlb[i].valid) {
            int vpn = machine->tlb[i].virtualPage;
            pageTable[vpn].use = pageTable[vpn].use || machine->tlb[i].use;
            pageTable[vpn].dirty = pageTable[vpn].dirty || machine->tlb[i].dirty;
        }
        machine->tlb[i].valid = false;
    }
    siguiente_victima_tlb = 0;
}

//----------------------------------------------------------------------
// AddrSpace::poner_en_tlb
// 	Copia la entrada pageTable[vpn] a la TLB. Usa una entrada inválida
//	si hay; si no, reemplaza una (FIFO provisional) guardando antes
//	use/dirty de la que sale en la tabla de páginas.
//----------------------------------------------------------------------

void AddrSpace::poner_en_tlb(unsigned int vpn)
{
    int indice = -1;
    for (int i = 0; i < TLBSize && indice == -1; i++){
        if (!machine->tlb[i].valid)
            indice = i;
    }

    if (indice == -1) {
        while (indice == -1) {
            int h = siguiente_victima_tlb;
            siguiente_victima_tlb = (siguiente_victima_tlb + 1) % TLBSize;
            if (machine->tlb[h].use) {
                pageTable[machine->tlb[h].virtualPage].use = true;
                machine->tlb[h].use = false;
            } else {
                indice = h;
            }
        }
        int vpn_saliente = machine->tlb[indice].virtualPage;
        pageTable[vpn_saliente].dirty = pageTable[vpn_saliente].dirty || machine->tlb[indice].dirty;
    }

    machine->tlb[indice] = pageTable[vpn];
    machine->tlb[indice].valid = true;
}

//----------------------------------------------------------------------
// AddrSpace::cargar_pagina
// 	Llena el marco "marco" con el contenido de la página virtual "vpn":
//	primero todo en ceros (así los datos no inicializados y la pila quedan
//	bien) y luego copia desde el ejecutable los bytes de code e initData
//	que caen dentro de esta página (sirve también para páginas mixtas).
//----------------------------------------------------------------------

void AddrSpace::cargar_pagina(unsigned int vpn, int marco)
{
    char *destino = &(machine->mainMemory[marco * PageSize]);
    bzero(destino, PageSize);

    int inicio_pagina = vpn * PageSize;
    int fin_pagina = inicio_pagina + PageSize;
    Segment *segmentos[2] = { &noff_header.code, &noff_header.initData };

    for (int s = 0; s < 2; s++) {
        int inicio = segmentos[s]->virtualAddr;
        int fin = inicio + segmentos[s]->size;
        if (inicio < inicio_pagina) inicio = inicio_pagina;   // parte del segmento
        if (fin > fin_pagina) fin = fin_pagina;               // que cae en esta página
        if (inicio < fin) {
            archivo_ejecutable->ReadAt(
                destino + (inicio - inicio_pagina),
                fin - inicio,
                segmentos[s]->inFileAddr + (inicio - segmentos[s]->virtualAddr));
        }
    }
}

//----------------------------------------------------------------------
// AddrSpace::expulsar_pagina
// 	Saca la página "vpn" de este espacio del marco "marco": trae use/dirty
//	de la TLB si la traducción está allí, la invalida, y si la página está
//	sucia la guarda en el swap. Se llama sobre el DUEÑO del marco.
//----------------------------------------------------------------------

void AddrSpace::expulsar_pagina(int vpn, int marco)
{
    for (int i = 0; i < TLBSize; i++) {
        if (machine->tlb[i].valid && machine->tlb[i].physicalPage == marco) {
            pageTable[vpn].use = pageTable[vpn].use || machine->tlb[i].use;
            pageTable[vpn].dirty = pageTable[vpn].dirty || machine->tlb[i].dirty;
            machine->tlb[i].valid = false;
        }
    }

    if (pageTable[vpn].dirty) {             // solo las modificadas van al swap
        if (pos_swap[vpn] == -1) {
            pos_swap[vpn] = bitmap_swap->Find();
            ASSERT(pos_swap[vpn] != -1);    // swap lleno
            if (pos_swap[vpn] > swap_pos_max)
                swap_pos_max = pos_swap[vpn];
        }
        archivo_swap->WriteAt(&(machine->mainMemory[marco * PageSize]),
                              PageSize, pos_swap[vpn] * PageSize);
        stats->numDiskWrites++;
    }
    DEBUG('v', "Pagina %d expulsada del marco %d%s\n", vpn, marco,
          pageTable[vpn].dirty ? " (guardada en swap)" : "");

    pageTable[vpn].valid = false;
    pageTable[vpn].physicalPage = -1;
    pageTable[vpn].use = false;
    pageTable[vpn].dirty = false;
    tabla_marcos[marco].dueno = NULL;
    tabla_marcos[marco].vpn = -1;
}

//----------------------------------------------------------------------
// AddrSpace::obtener_marco
// 	Devuelve un marco libre; si no hay, elige víctima con Second Chance
//	sobre los marcos (reloj) y la expulsa.
//----------------------------------------------------------------------

int AddrSpace::obtener_marco()
{
    int marco = machine->bitmap_marc->Find();
    if (marco != -1)
        return marco;

    while (true) {
        marco = reloj_marcos;
        reloj_marcos = (reloj_marcos + 1) % NumPhysPages;
        AddrSpace *dueno = tabla_marcos[marco].dueno;
        int vpn = tabla_marcos[marco].vpn;
        ASSERT(dueno != NULL);

        // los bits más recientes pueden estar en la TLB
        for (int i = 0; i < TLBSize; i++) {
            if (machine->tlb[i].valid && machine->tlb[i].physicalPage == marco) {
                dueno->pageTable[vpn].use =
                    dueno->pageTable[vpn].use || machine->tlb[i].use;
                dueno->pageTable[vpn].dirty =
                    dueno->pageTable[vpn].dirty || machine->tlb[i].dirty;
                machine->tlb[i].use = false;
            }
        }

        if (dueno->pageTable[vpn].use) {
            dueno->pageTable[vpn].use = false;     // segunda oportunidad
        } else {
            dueno->expulsar_pagina(vpn, marco);
            return marco;
        }
    }
}

//----------------------------------------------------------------------
// AddrSpace::atender_falta_pagina
// 	Llamado desde ExceptionHandler cuando ocurre PageFaultException.
//	1) valida la página;
//	2) si la página NO está en memoria: toma un marco libre y la carga;
//	3) en ambos casos deja la traducción en la TLB.
//	El PC NO se avanza: la instrucción se repite y ahora sí traduce.
//
//	Versión inicial (Fase 3): sin SWAP ni reemplazo de marcos; si no hay
//	marco libre aborta (pendiente Fase 5).
//----------------------------------------------------------------------

bool AddrSpace::atender_falta_pagina(unsigned int vpn)
{
    guarda_cerrojo_vm guarda;
    ASSERT(machine->tlb != NULL);

    if (vpn >= numPages) {      // con TLB, Translate no revisa este caso
        printf("Direccion fuera del espacio de direcciones (pagina %u, el proceso tiene %u)\n",
               vpn, numPages);
        ASSERT(false);
    }

    if (!pageTable[vpn].valid) {           
        stats->numPageFaults++;
        int marco = obtener_marco();
        if (pos_swap[vpn] != -1) {         
            archivo_swap->ReadAt(&(machine->mainMemory[marco * PageSize]),
                                 PageSize, pos_swap[vpn] * PageSize);
            stats->numDiskReads++;
        } else {
            cargar_pagina(vpn, marco);      
        }
        pageTable[vpn].physicalPage = marco;
        pageTable[vpn].valid = true;
        pageTable[vpn].use = false;
        pageTable[vpn].dirty = false;
        tabla_marcos[marco].dueno = this;
        tabla_marcos[marco].vpn = vpn;
        DEBUG('v', "Pagina %u cargada en el marco %d\n", vpn, marco);
    } else {
        DEBUG('v', "Pagina %u ya estaba en memoria (fallo de TLB)\n", vpn);
    }

    poner_en_tlb(vpn);
    return true;
}
#endif // VM