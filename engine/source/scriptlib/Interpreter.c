/*
 * OpenBOR - http://www.chronocrash.com
 * -----------------------------------------------------------------------
 * All rights reserved, see LICENSE in OpenBOR root for details.
 *
 * Copyright (c) 2004 - 2013 OpenBOR Team
 */

#include "openborscript.h"
#include "Interpreter.h"
#include "ImportCache.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef DC
#include <arch/timer.h>
#endif

void Interpreter_Init(Interpreter *pinterpreter, LPCSTR name, List *pflist)
{
    memset(pinterpreter, 0, sizeof(Interpreter));
    StackedSymbolTable_Init(&(pinterpreter->theSymbolTable), name);
    Parser_Init(&(pinterpreter->theParser));
    pinterpreter->ptheFunctionList = pflist;
    List_Init(&(pinterpreter->theImportList));
    List_Init(&(pinterpreter->theInstructionList));
    List_Init(&(pinterpreter->paramList));
    Stack_Init(&(pinterpreter->theDataStack));
    Stack_Init(&(pinterpreter->theLabelStack));
    pp_context_init(&(pinterpreter->theContext));
}

void Interpreter_Clear(Interpreter *pinterpreter)
{
    int i, size, small = pinterpreter->compat_small;
    Instruction *pinstruction = NULL;
    ScriptVariant *pvariant = NULL;

    if(!small) pp_context_destroy(&(pinterpreter->theContext));

    /* compat: soltar los #import que usaba este script */
    for(i = 0; i < pinterpreter->compat_nimports; i++)
    {
        ImportNode_Release((ImportNode *)pinterpreter->compat_imports[i]);
    }
    free(pinterpreter->compat_imports);
    pinterpreter->compat_imports = NULL;
    pinterpreter->compat_nimports = 0;

    StackedSymbolTable_Clear(&(pinterpreter->theSymbolTable));
    if(!small) Parser_Clear(&(pinterpreter->theParser));
    if(pinterpreter->theInstructionList.solidlist)
    {
        size = pinterpreter->theInstructionList.size;
        for(i = 0; i < size; i++)
        {
            if(pinterpreter->compat_slab)
            {
                Instruction_ClearCompact(pinterpreter->theInstructionList.solidlist[i]);
            }
            else
            {
                Instruction_Clear(pinterpreter->theInstructionList.solidlist[i]);
                free((void *)pinterpreter->theInstructionList.solidlist[i]);
            }
            pinterpreter->theInstructionList.solidlist[i] = NULL;
        }
        while(pinterpreter->compat_slab)       /* cadena de trozos: el primer puntero de cada uno es el siguiente */
        {
            void *compat_nx = *(void **)pinterpreter->compat_slab;
            free(pinterpreter->compat_slab);
            pinterpreter->compat_slab = compat_nx;
        }
    }
    else
    {
        FOREACH(
            pinterpreter->theInstructionList,
            pinstruction = (Instruction *)List_Retrieve(&(pinterpreter->theInstructionList));
            Instruction_Clear(pinstruction);
            free((void *)pinstruction);
            pinstruction = NULL;
        );
    }
    while(!Stack_IsEmpty(&(pinterpreter->theDataStack)))
    {
        pvariant = (ScriptVariant *)Stack_Top(&(pinterpreter->theDataStack));
        ScriptVariant_Clear(pvariant);
        free((void *)pvariant);
        Stack_Pop(&(pinterpreter->theDataStack));
    }
    List_Clear(&(pinterpreter->theLabelStack));
    List_Clear(&(pinterpreter->theInstructionList));
    List_Clear(&(pinterpreter->paramList));
    memset(pinterpreter, 0, small ? INTERPRETER_RT_SIZE : sizeof(Interpreter));
}


/******************************************************************************
*  ParseText -- This method parses the text in scriptText into a string of
*               byte-codes for the interpreter to execute.
*  Parameters: scriptText -- an LPCSTR containing the script to be parsed.
*              startingLineNumber -- The line number the script starts on
*                                    (For use in HTML-based scripts)
*              dwSourceContext -- DWORD which contains a host provided context
*                                 for the script being parsed.
*  Returns: E_FAIL if parser errors found else S_OK
******************************************************************************/
HRESULT Interpreter_ParseText(Interpreter *pinterpreter, LPSTR scriptText,
                              ULONG startingLineNumber, LPCSTR path)
{

    //Parse the script
    Parser_ParseText(&(pinterpreter->theParser), &(pinterpreter->theContext),
                     &(pinterpreter->theInstructionList), scriptText, startingLineNumber, path );

    if(pinterpreter->theParser.errorFound)
    {
        return E_FAIL;
    }
    else
    {
        return S_OK;
    }
}

/******************************************************************************
*  PutValue -- This method copies the VARIANT in pValue into the symbol
*  designated by variable.
*  Parameters: variable -- a LPCSTR which denotes which symbol to copy this
*                          value into.
*              pValue -- a pointer to a ScriptVariant which contains the value
*                        to be copied into the symbol.
*  Returns: S_OK
*           E_INVALIDARG
*           E_FAIL
******************************************************************************/
HRESULT Interpreter_PutValue(Interpreter *pinterpreter, LPCSTR variable, ScriptVariant *pValue , int refFlag)
{
    HRESULT hr = E_FAIL;
    Instruction *pref = NULL;
    Symbol *pSymbol = NULL;
    //Check arguments
    if ((pValue == NULL) || (variable == NULL ))
    {
        hr = E_FAIL;
    }
    else
    {
        //Get the CSymbol that contains the VARIANT we need
        pref = (Instruction *)List_Retrieve(&(pinterpreter->theInstructionList));
        if(refFlag && pref->theRef)
        {
            *(pref->theRef) = *pValue;
            hr = S_OK;
        }
        else if (StackedSymbolTable_FindSymbol(&(pinterpreter->theSymbolTable), variable, &pSymbol ))
        {
            //Copy the valye from the argument to the CSymbol
            ScriptVariant_Copy(&(pSymbol->var), pValue);
            if(refFlag && pSymbol->theRef)
            {
                pref->theRef = pSymbol->theRef->theVal;
            }
            hr = S_OK;
        }
    }

    return hr;
}

/******************************************************************************
*  GetValue -- This method copies the VARIANT in the symbol designated by
*              variable into the ScriptVariant.
*  Parameters: variable -- a LPCSTR which denotes which symbol to copy this
*                          value from.
*              pValue -- a pointer to a ScriptVariant into which to copy the
*                        value.
*  Returns: S_OK
*           E_INVALIDARG
*           E_FAIL
******************************************************************************/
HRESULT Interpreter_GetValue(Interpreter *pinterpreter, LPCSTR variable, ScriptVariant *pValue)
{
    HRESULT hr = E_FAIL;

    //Get the CSymbol that contains the VARIANT we need
    Symbol *pSymbol = NULL;

    if (StackedSymbolTable_FindSymbol(&(pinterpreter->theSymbolTable), variable, &pSymbol ))
    {
        //Copy the value from the symbol to the result VARIANT
        ScriptVariant_Copy(pValue, &(pSymbol->var));
        hr = S_OK;
    }

    return hr;
}

HRESULT Interpreter_GetValueByRef(Interpreter *pinterpreter, LPCSTR variable, ScriptVariant **ppValue )
{
    HRESULT hr = E_FAIL;

    //Get the CSymbol that contains the VARIANT we need
    Symbol *pSymbol = NULL;

    if (StackedSymbolTable_FindSymbol(&(pinterpreter->theSymbolTable), variable, &pSymbol ))
    {
        //Copy the value from the symbol to the result VARIANT
        *ppValue = pSymbol->theRef->theVal;
        hr = S_OK;
    }

    return hr;
}

/******************************************************************************
*  Call -- This method calls the method designated by variable, assuming it
*          exists in the script somewhere.  If there is a return value, it is
*          placed into the pRetValue ScriptVariant.
*  Parameters: method -- a LPCSTR which denotes the method to call
*              pRetValue -- a pointer to a ScriptVariant which accepts the
*                           return value, if any.
*  Returns: S_OK
*           E_FAIL
******************************************************************************/
HRESULT Interpreter_Call(Interpreter *pinterpreter)
{
    HRESULT hr = E_FAIL;
    Instruction **temp = pinterpreter->pCurrentCall;
    Instruction **pCurrentCall = (Instruction **)(pinterpreter->pCurrentInstruction);
    Instruction *currentCall;
    ScriptVariant *pretvar;
    static char buf[256];
    int i;

    if(pCurrentCall == NULL)
    {
        hr = E_FAIL;
        goto endcall;
    }
    pinterpreter->pCurrentCall = pCurrentCall;
    currentCall = *((Instruction **)(pinterpreter->pCurrentInstruction));
    //Search for the specified entry point.
    if (currentCall->ptheJumpTarget)
    {
        pinterpreter->pCurrentInstruction = currentCall->ptheJumpTarget;
        hr = Interpreter_EvaluateCall(pinterpreter);
    }
    else if( currentCall->functionRef)
    {
        pretvar = currentCall->theVal;
        // ScriptVariant_Clear(pretvar); // commenting this out since ScriptVariant_ChangeType is now doing the job
#ifdef DC
        {
            /* medida: la funcion del motor mas lenta llamada desde scripts en el cuadro (solo si > 2 ms) */
            extern unsigned dc_fn_max_us;
            extern char dc_fn_max_name[32];
            extern int dc_profile;
            uint64 t0 = dc_profile ? timer_us_gettime64() : 0;
            unsigned us;
            hr = currentCall->functionRef((ScriptVariant **)currentCall->theRefList->solidlist, &(pretvar), (int)currentCall->theRef->lVal);
            us = dc_profile ? (unsigned)(timer_us_gettime64() - t0) : 0;
            if(dc_profile)
            {
                /* acumulado por funcion del motor (se imprime en el volcado) */
                extern struct dc_facc { void *f; char name[28]; unsigned long long us; unsigned n; } dc_facc[64];
                extern int dc_facc_n;
                int q;
                for(q = 0; q < dc_facc_n && dc_facc[q].f != (void *)currentCall->functionRef; q++);
                if(q == dc_facc_n && dc_facc_n < 64)
                {
                    dc_facc[q].f = (void *)currentCall->functionRef;
                    if(List_Includes(pinterpreter->ptheFunctionList, currentCall->functionRef))
                        strncpy(dc_facc[q].name, List_GetName(pinterpreter->ptheFunctionList), 27);
                    else strcpy(dc_facc[q].name, "?");
                    dc_facc[q].name[27] = 0;
                    dc_facc[q].us = 0;
                    dc_facc[q].n = 0;
                    dc_facc_n++;
                }
                if(q < dc_facc_n) { dc_facc[q].us += us; dc_facc[q].n++; }
            }
            /* compat: openborconstant("ANI_X") con un literal devuelve siempre lo mismo (~670 llamadas por cuadro en
               st2). La primera vez que da un entero, la llamada pasa a NOOP y su valor (ya calculado en theVal) se
               queda: el argumento es el theVal de la CONSTSTR justo anterior, que es lo que distingue un literal de
               una variable (velo.c llama con variables y esas NO se pliegan). */
            if(!FAILED(hr) && (void *)currentCall->functionRef == (void *)openbor_transconst && pretvar &&
                    pretvar->vt == VT_INTEGER && currentCall->theRef && currentCall->theRef->lVal == 1 &&
                    currentCall->theRefList && currentCall->theRefList->size == 1)
            {
                Instruction *prev = pCurrentCall[-1];
                if(prev && prev->OpCode == CONSTSTR && prev->theVal == (ScriptVariant *)currentCall->theRefList->solidlist[0])
                {
                    currentCall->OpCode = NOOP;
                }
            }
            if(us > 2000 && us > dc_fn_max_us)
            {
                dc_fn_max_us = us;
                if(List_Includes(pinterpreter->ptheFunctionList, currentCall->functionRef))
                    strncpy(dc_fn_max_name, List_GetName(pinterpreter->ptheFunctionList), 31);
                else strcpy(dc_fn_max_name, "?");
                dc_fn_max_name[31] = 0;
            }
        }
#else
        hr = currentCall->functionRef((ScriptVariant **)currentCall->theRefList->solidlist, &(pretvar), (int)currentCall->theRef->lVal);
#endif
        if(FAILED(hr))
        {
            /* compat-2397 tolerante: registrar y seguir en vez de apagar el motor */
            static void *seenref[64];
            static int seencnt[64];
            static int nseen = 0;
            int si, quiet = 0;
            for(si = 0; si < nseen && seenref[si] != (void *)currentCall->functionRef; si++);
            if(si == nseen && nseen < 64) { seenref[nseen] = (void *)currentCall->functionRef; seencnt[nseen++] = 0; }
            if(si < 64 && ++seencnt[si] > 5) quiet = 1;
            hr = S_OK;
            if(quiet) goto compat_tolerated;
            List_Includes(pinterpreter->ptheFunctionList, currentCall->functionRef);
            printf("Script function '%s' returned an exception (ignorada, compat 2397).\n", List_GetName(pinterpreter->ptheFunctionList));
            if(currentCall->theRef->lVal)
            {
                printf(" parameters: ");
                for(i = 0; i < (int)currentCall->theRef->lVal; i++)
                {
                    ScriptVariant_ToString(((ScriptVariant **)currentCall->theRefList->solidlist)[i], buf);
                    if(((ScriptVariant **)currentCall->theRefList->solidlist)[i]->vt == VT_STR)
                    {
                        printf("\"%s\", ", buf);
                    }
                    else
                    {
                        printf("%s, ", buf);
                    }
                }
                printf(" \n ");
            }
compat_tolerated:
            ;
        }
    }
    else
    {
        hr = E_FAIL;
        goto endcall;
    }
    //jump back
    if (SUCCEEDED(hr))
    {
        pinterpreter->pCurrentInstruction = pCurrentCall;
    }
    pinterpreter->pCurrentCall = temp;


endcall:
    //Reset the m_bCallCompleted flag back to false
    pinterpreter->bCallCompleted = !pinterpreter->bReset;

    return hr;
}


/******************************************************************************
*  EvaluateImmediate -- This method scans the instruction list and evaluates
*  any immediate code that may be present.  In the instruction list, immediate
*  code is preceeded by an IMMEDIATE instruction, and followed by a DEFERRED
*  instruction.
*  Parameters: none
*  Returns: S_OK
*           E_FAIL
******************************************************************************/
HRESULT Interpreter_EvaluateImmediate(Interpreter *pinterpreter)
{
    BOOL bImmediate = FALSE;
    HRESULT hr = S_OK;
    Instruction *pInstruction = NULL;
    int size, index;

    if(pinterpreter->bHasImmediateCode)
    {
        //Run through all the instructions in the list, only executing those wrapped
        //by IMMEDIATE and DEFERRED.
        size = pinterpreter->theInstructionList.size;
        for(index = 0; index < size; index++)
        {
            pInstruction = (Instruction *)(pinterpreter->theInstructionList.solidlist[index]);
            //Check the current mode
            if (pInstruction->OpCode == IMMEDIATE)
            {
                bImmediate = TRUE;
            }
            else if (pInstruction->OpCode == DEFERRED)
            {
                bImmediate = FALSE;
            }

            //If the current mode is Immediate, then evaluate the instruction
            if (bImmediate)
            {
                pinterpreter->pCurrentInstruction = ((Instruction **)pinterpreter->theInstructionList.solidlist) + index;
                hr = Interpreter_EvalInstruction(pinterpreter);
            }
            //If we failed, then we need to break out of this loop
            if (FAILED(hr))
            {
                break;
            }
        }
    }

    //The "main" function isn't technically immediate code, but it is the well
    //known entry point into C code, so we call it as part of immediate execution.
    //Don't call "main" if it has already been called once.
    if (!pinterpreter->bMainCompleted)
    {
        if(pinterpreter->pMainEntry)
        {
            pinterpreter->pCurrentInstruction = pinterpreter->pMainEntry;
            hr = Interpreter_EvaluateCall(pinterpreter);
        }
        else
        {
            hr = E_FAIL;
        }
        if (SUCCEEDED(hr))
            //Set the m_bMainCompleted flag
        {
            pinterpreter->bMainCompleted = TRUE;
        }
        //else printf("error: %s\n", pinterpreter->theSymbolTable.name);
        pinterpreter->bCallCompleted = FALSE;
    }

    pinterpreter->bReset = FALSE;

    return hr;
}

/******************************************************************************
*  EvaluateCall -- This method evaluates the byte-code of a single call into
*  this interpreter.
*  Parameters: none
*  Returns: S_OK
*           E_FAIL
******************************************************************************/
HRESULT Interpreter_EvaluateCall(Interpreter *pinterpreter)
{
    HRESULT hr = S_OK;
    //Evaluate instructions until an error occurs or until the m_bCallCompleted
    //flag is set to true.
    while( ( SUCCEEDED(hr) ) && ( !pinterpreter->bCallCompleted )) //pinterpreter->bReset &&
    {
        hr = Interpreter_EvalInstruction(pinterpreter);
    }
    return hr;
}


/******************************************************************************
*  UNARYOP -- The unary ops( +, -, !, etc. ) all work the same, so this macro
*  helps clean up the code.  It pops one value off the stack, applies the
*  specified operator to it, and pushes the result.
******************************************************************************/
//only 'compile', dont realy use the operator.
#define COMPILEUNARYOP \
	if (pinterpreter->theDataStack.size >= 1){ \
		pSVar1 = Stack_Top(&(pinterpreter->theDataStack)); \
		pInstruction->theRef = pSVar1;\
	} else hr = E_FAIL;

//else
//HandleRuntimeError( pInstruction, STACK_FAILURE, this );

#define UNARYOP(x) \
	x(pInstruction->theRef);


/******************************************************************************
*  BINARYOP -- The binary ops( +, -, <, ==, etc. ) all work the same, so this
*  macro helps clean up the code.  It pops two values off the stack, applies
*  the specified operator to them, and pushes the result.
******************************************************************************/
//only 'compile', dont realy use the operator
#define COMPILEBINARYOP \
	if (pinterpreter->theDataStack.size >= 2){ \
		pSVar2 = Stack_Top(&(pinterpreter->theDataStack)); \
		Stack_Pop(&(pinterpreter->theDataStack)); \
		pSVar1 = Stack_Top(&(pinterpreter->theDataStack)); \
		Stack_Pop(&(pinterpreter->theDataStack)); \
		pRetVal = (ScriptVariant*)malloc(sizeof(ScriptVariant));\
		ScriptVariant_Init(pRetVal);\
		Stack_Push(&(pinterpreter->theDataStack),(void*)pRetVal); \
		pInstruction->theVal = pRetVal;\
		pInstruction->theRef = pSVar1;\
		pInstruction->theRef2 = pSVar2;\
	} else hr = E_FAIL;

//else
//HandleRuntimeError( pInstruction, STACK_FAILURE, this );

#define BINARYOP(x)  \
	ScriptVariant_Copy(pInstruction->theVal, x(pInstruction->theRef, pInstruction->theRef2));

#ifdef DC
/* Programa compacto en TROZOS de 4 KB encadenados (antes un bloque unico): con el monton hecho migas no habia 500 KB
   seguidos para el bloque de un script grande (rose.c de franky: 13812 instrucciones), la compactacion se saltaba y el
   programa se quedaba en miles de nodos sueltos que troceaban todo el monton (2,9 MB libres, hueco mayor 52 KB: st1h no
   cargaba tras otra fase). Las instrucciones se usan por puntero (solidlist[i]), no hace falta que esten seguidas.
   Tampoco hay ya tabla de traduccion (otros 75 KB seguidos): cada valor viejo guarda la direccion del nuevo. */
#define COMPAT_CHUNK 4080
#define COMPAT_FWD ((VARTYPE)0x5AFEC0DE)
typedef struct compat_chunk { struct compat_chunk *next; unsigned used, cap; } compat_chunk;
static void *compat_chunk_alloc(compat_chunk **cur, size_t n)
{
    void *r;
    n = (n + 7) & ~(size_t)7;
    while(*cur && (*cur)->used + n > (*cur)->cap) *cur = (*cur)->next;
    if(!*cur) return NULL;
    r = (char *)(*cur) + (*cur)->used;
    (*cur)->used += n;
    return r;
}
static ScriptVariant *compat_remap(ScriptVariant *p)
{
    if(p && p->vt == COMPAT_FWD) return (ScriptVariant *)p->ptrVal;
    return p;                       /* no es de este programa (p. ej. de un #import): se queda */
}
long compat_compact_saved = 0;      /* bytes ahorrados (estimado: lo liberado menos los trozos) */
static void compat_compact_program(Interpreter *pinterpreter, int size)
{
    int i, j, nv = 0, nl = 0, np = 0, maxp = 0, nchunks, c;
    size_t rs = (INSTRUCTION_RT_SIZE + 3) & ~3, total, hdr = (sizeof(compat_chunk) + 7) & ~(size_t)7, maxitem, csize;
    compat_chunk *first = NULL, *last = NULL, *cur, *ck;
    long freed = 0;
    extern size_t malloc_usable_size(void *);
    for(i = 0; i < size; i++)
    {
        Instruction *in = (Instruction *)pinterpreter->theInstructionList.solidlist[i];
        if(in->theVal) nv++;
        if(in->OpCode == CALL && in->theRefList)
        {
            nl++;
            np += in->theRefList->size;
            if(in->theRefList->size > maxp) maxp = in->theRefList->size;
        }
    }
    maxitem = (rs + 7) & ~(size_t)7;
    if(maxitem < ((sizeof(List) + 7) & ~(size_t)7)) maxitem = (sizeof(List) + 7) & ~(size_t)7;
    if(maxitem < (((size_t)maxp * sizeof(void *) + 7) & ~(size_t)7)) maxitem = ((size_t)maxp * sizeof(void *) + 7) & ~(size_t)7;
    csize = COMPAT_CHUNK;
    if(csize < hdr + maxitem * 8) csize = hdr + maxitem * 8;
    /* cada elemento redondeado a 8; en cada trozo se pierde como mucho un elemento */
    total = (size_t)nv * ((sizeof(ScriptVariant) + 7) & ~(size_t)7) + (size_t)nl * ((sizeof(List) + 7) & ~(size_t)7) +
            (size_t)np * sizeof(void *) + (size_t)nl * 8 + (size_t)size * ((rs + 7) & ~(size_t)7);
    nchunks = (int)(total / (csize - hdr - maxitem)) + 2;
    if(hdr + total + maxitem <= csize)      /* programa pequeno (la mayoria): un solo trozo a su medida */
    {
        csize = hdr + total + maxitem;
        nchunks = 1;
    }
    for(c = 0; c < nchunks; c++)
    {
        ck = (compat_chunk *)malloc(csize);
        if(!ck)
        {
            while(first) { ck = first->next; free(first); first = ck; }
            return;                 /* sin memoria: se queda como estaba (funciona igual) */
        }
        ck->next = NULL; ck->used = (unsigned)hdr; ck->cap = (unsigned)csize;
        if(last) last->next = ck; else first = ck;
        last = ck;
    }
    /* 1) valores: copia y direccion nueva guardada en el viejo */
    cur = first;
    for(i = 0; i < size; i++)
    {
        Instruction *in = (Instruction *)pinterpreter->theInstructionList.solidlist[i];
        if(in->theVal)
        {
            ScriptVariant *nvp = (ScriptVariant *)compat_chunk_alloc(&cur, sizeof(ScriptVariant));
            *nvp = *in->theVal;
            in->theVal->ptrVal = nvp;
            in->theVal->vt = COMPAT_FWD;
        }
    }
    /* 2) instrucciones y listas de parametros, con las referencias recolocadas (los viejos siguen vivos) */
    for(i = 0; i < size; i++)
    {
        Instruction *old = (Instruction *)pinterpreter->theInstructionList.solidlist[i];
        Instruction *in = (Instruction *)compat_chunk_alloc(&cur, rs);
        memcpy(in, old, INSTRUCTION_RT_SIZE);
        in->theVal = compat_remap(old->theVal);
        in->theRef = compat_remap(old->theRef);
        if(old->OpCode != CALL)
        {
            in->theRef2 = compat_remap(old->theRef2);
        }
        else if(old->theRefList)
        {
            List *ol = old->theRefList;
            List *ls = (List *)compat_chunk_alloc(&cur, sizeof(List));
            void **ps = (void **)compat_chunk_alloc(&cur, (ol->size ? ol->size : 1) * sizeof(void *));
            *ls = *ol;
            ls->solidlist = ps;
            for(j = 0; j < ol->size; j++)
            {
                ps[j] = compat_remap((ScriptVariant *)ol->solidlist[j]);
            }
            in->theRefList = ls;
        }
        /* la direccion nueva se apunta en un campo de la vieja que ya no se usa (Label, solo para compilar) */
        old->Label = (CHAR *)in;
    }
    /* 3) liberar lo viejo (ya nadie lo consulta) */
    for(i = 0; i < size; i++)
    {
        Instruction *old = (Instruction *)pinterpreter->theInstructionList.solidlist[i];
        pinterpreter->theInstructionList.solidlist[i] = (Instruction *)old->Label;
        if(old->OpCode == CALL && old->theRefList)
        {
            List *ol = old->theRefList;
            freed += malloc_usable_size(ol) + (ol->solidlist ? malloc_usable_size(ol->solidlist) : 0) + 8;
            free(ol->solidlist);
            free(ol);
        }
        if(old->theVal)
        {
            freed += malloc_usable_size(old->theVal) + 4;
            free(old->theVal);
        }
        freed += malloc_usable_size(old) + 4;
        free(old);
    }
    /* los trozos que sobran se devuelven y el ultimo usado se recorta a lo ocupado (encoger no lo mueve) */
    if(cur)
    {
        if(nchunks > 1 && cur->used + 64 < cur->cap)
        {
            void *compat_sh = realloc(cur, cur->used);
            (void)compat_sh;
        }
        ck = cur->next;
        cur->next = NULL;
        while(ck) { compat_chunk *nx = ck->next; free(ck); nchunks--; ck = nx; }
    }
    pinterpreter->compat_slab = first;
    compat_compact_saved += freed - (long)nchunks * (long)csize;
}
#endif

HRESULT Interpreter_CompileInstructions(Interpreter *pinterpreter)
{
    int i, j, t, size;
    Instruction *pInstruction = NULL;
    Token *pToken ;
    Symbol *pSymbol = NULL;
    LPCSTR pLabel = NULL;
    ScriptVariant *pSVar1 = NULL;
    ScriptVariant *pSVar2 = NULL;
    ScriptVariant *pRetVal = NULL;
    ImportNode *pImport = NULL;
    HRESULT hr = S_OK;

    // Import any scripts named in #import directives (parsed by the preprocessor)
    size = pinterpreter->theContext.imports.size;
    List_Reset(&(pinterpreter->theContext.imports));
    for(i = 0; i < size; i++)
    {
        pLabel = List_GetName(&(pinterpreter->theContext.imports));
        pImport = ImportCache_ImportFile(pLabel);
        if(pImport == NULL)
        {
            return E_FAIL;    // ImportCache should print out the error message
        }
        List_InsertAfter(&(pinterpreter->theImportList), pImport, pLabel);
        /* compat: apuntar la referencia para poder liberar la cache de #import */
        pinterpreter->compat_imports = realloc(pinterpreter->compat_imports, sizeof(void *) * (pinterpreter->compat_nimports + 1));
        pinterpreter->compat_imports[pinterpreter->compat_nimports++] = pImport;
        ImportNode_AddRef(pImport);
        List_GotoNext(&(pinterpreter->theContext.imports));
    }

    // We are done appending to the script at this point, so free the preprocessor context
    pp_context_destroy(&(pinterpreter->theContext));

#ifdef USE_INDEX
    // it seems the list is used readonly here, so lets create an index for faster lookup
    List_CreateIndices(&(pinterpreter->theInstructionList));
#endif

    if(List_FindByName(&(pinterpreter->theInstructionList), "main"))
    {
        pinterpreter->mainEntryIndex = List_GetIndex(&(pinterpreter->theInstructionList));
    }
    else
    {
        pinterpreter->mainEntryIndex = -1;
    }
    if(List_FindByName(&(pinterpreter->theInstructionList), "ondestroy"))
    {
        pinterpreter->clearEntryIndex = List_GetIndex(&(pinterpreter->theInstructionList));
    }
    else
    {
        pinterpreter->clearEntryIndex = -1;
    }
    if(List_FindByName(&(pinterpreter->theInstructionList), "oncreate"))
    {
        pinterpreter->initEntryIndex = List_GetIndex(&(pinterpreter->theInstructionList));
    }
    else
    {
        pinterpreter->initEntryIndex = -1;
    }
    List_Reset(&(pinterpreter->theInstructionList));
    size = List_GetSize(&(pinterpreter->theInstructionList));
    for(i = 0; i < size; i++)
    {
        pInstruction = (Instruction *)List_Retrieve(&(pinterpreter->theInstructionList));

        //char pStr[256];
        //Instruction_ToString(pInstruction, pStr);
        //printf("%s\n", pStr);
        //The OpCode will tell us what operation to perform.
        switch( pInstruction->OpCode )
        {
            //Push a constant string
        case CONSTSTR:
            //Push a constant double
        case CONSTDBL:
            //Push a constant integer
        case CONSTINT:
            //convert to constant first
            Instruction_ConvertConstant(pInstruction);
            Instruction_NewData(pInstruction);
            Stack_Push(&(pinterpreter->theDataStack), (void *)pInstruction->theVal);
            break;

            //Load a value into the data stack
        case LOAD:
            hr = Interpreter_GetValueByRef(pinterpreter, pInstruction->theToken->theSource, &(pInstruction->theRef));
            // cache value
            Instruction_NewData(pInstruction);
            //push the value, not ref
            Stack_Push(&(pinterpreter->theDataStack), (void *)(pInstruction->theVal));
            break;

            //Save a value from the data stack
        case SAVE:
            pSVar2 = (ScriptVariant *)Stack_Top(&(pinterpreter->theDataStack));
            Stack_Pop(&(pinterpreter->theDataStack));
            hr = Interpreter_GetValueByRef(pinterpreter, pInstruction->theToken->theSource, &(pInstruction->theRef));
            pInstruction->theRef2 = pSVar2;
            break;

            //use the UNARYOP macro to do an AutoIncrement
        case INC:
            //use the UNARYOP macro to do an AutoDecrement
        case DEC:
            //use the UNARYOP macro to do a unary plus
        case POS:
            //use the UNARYOP macro to do a unary minus
        case NEG:
            //use the UNARYOP macro to do a logical not
        case NOT:
            COMPILEUNARYOP;
            break;

            //Use the BINARYOP macro to do a multipy
        case MUL:
            //Use the BINARYOP macro to do a divide
        case DIV:
            //Use the BINARYOP macro to do a mod
        case MOD:
            //Use the BINARYOP macro to do an add
        case ADD:
            //Use the BINARYOP macro to do a subtract
        case SUB:
            //Use the BINARYOP macro to do an left shift
        case SHL:
            //Use the BINARYOP macro to do a right shift
        case SHR:
            //Use the BINARYOP macro to do a greater than- equal
        case GE:
            //Use the BINARYOP macro to do a less than- equal
        case LE:
            //Use the BINARYOP macro to do a less than
        case LT:
            //Use the BINARYOP macro to do a greater than
        case GT:
            //Use the BINARYOP macro to do an equality
        case EQ:
            //Use the BINARYOP macro to do a not-equal
        case NE:
            //Use the BINARYOP macro to do a logical OR
        case OR:
            //Use the BINARYOP macro to do a logical AND
        case AND:
            //Use the BINARYOP macro to do a bitwise OR
        case BIT_OR:
            //Use the BINARYOP macro to do a bitwise XOR
        case XOR:
            //Use the BINARYOP macro to do a bitwise AND
        case BIT_AND:
            COMPILEBINARYOP;
            break;

            //Create a new CSymbol and add it to the symbol table
        case DATA:

            //Create a new CSymbol and add it to the symbol table
        case PARAM:
            Instruction_NewData(pInstruction); //cache the the new variant
            pToken = pInstruction->theToken;
            pSymbol = (Symbol *)malloc(sizeof(Symbol));
            Symbol_Init(pSymbol, pToken->theSource, 0, NULL, pInstruction);
            StackedSymbolTable_AddSymbol(&(pinterpreter->theSymbolTable), pSymbol );
            break;

            //Call the specified method, and pass in a ScriptVariant* to receive the
            //return value.  If it's not NULL, then push it onto the data stack.
        case CALL:
            //We need to be able to jump back to this instruction when the call is
            //over, so copy this instruction's label onto the label stack
            pLabel = List_GetName(&(pinterpreter->theInstructionList));
            pToken = pInstruction->theToken;

            pInstruction->functionRef = NULL;
            //cache the jump target
            if(List_FindByName(&(pinterpreter->theInstructionList), pToken->theSource))
            {
                pInstruction->theJumpTargetIndex = List_GetIndex(&(pinterpreter->theInstructionList));
                pInstruction->jumpTargetType = 1;
                List_FindByName(&(pinterpreter->theInstructionList), pLabel); //hop back
            }
            else if(ImportList_GetFunctionPointer(&(pinterpreter->theImportList), pToken->theSource))
            {
                pInstruction->ptheJumpTarget = ImportList_GetFunctionPointer(&(pinterpreter->theImportList), pToken->theSource);
                assert((size_t)pInstruction->ptheJumpTarget >= size); // should be true in any sane environments
            }
            else if(List_FindByName( pinterpreter->ptheFunctionList, pToken->theSource))
            {
                pInstruction->functionRef = (SCRIPTFUNCTION)List_Retrieve(pinterpreter->ptheFunctionList);
            }
            else // can't find the jump target
            {
                printf("Script compile error: can't find function '%s'\n", pToken->theSource);
                hr = E_FAIL;
            }
            //cache the paramCount
            pSVar1 = (ScriptVariant *)Stack_Top(&(pinterpreter->theDataStack));
            Stack_Pop(&(pinterpreter->theDataStack));
            pInstruction->theRef = pSVar1;
            //printf("#%u\n", pInstruction->theRef);
            // alloc the param ref list;
            pInstruction->theRefList = (List *)malloc(sizeof(List));
            List_Init(pInstruction->theRefList);
            //cache parameter list
            for(j = 0; j < pSVar1->lVal; j++)
            {
                pSVar2 = (ScriptVariant *)Stack_Top(&(pinterpreter->theDataStack));
                Stack_Pop(&(pinterpreter->theDataStack));
                List_InsertAfter(pInstruction->theRefList, (void *)pSVar2, NULL);
            }
            List_Solidify(pInstruction->theRefList);
            //cache the return value
            Instruction_NewData(pInstruction);
            if(!Script_MapStringConstants(pInstruction))
            {
                hr = E_FAIL;
            }
            List_GotoNext(&(pinterpreter->theInstructionList));
            if(((Instruction *)List_Retrieve(&(pinterpreter->theInstructionList)))->OpCode != CLEAN)
            {
                Stack_Push(&(pinterpreter->theDataStack), pInstruction->theVal);
            }
            List_GotoPrevious(&(pinterpreter->theInstructionList));
            break;

            //Jump to the specified label
        case JUMP:
            pLabel = pInstruction->Label;
            //cache the jump target
            if(List_FindByName(&(pinterpreter->theInstructionList), pLabel))
            {
                pInstruction->theJumpTargetIndex = List_GetIndex(&(pinterpreter->theInstructionList));
                pInstruction->jumpTargetType = 1;
                List_Includes(&(pinterpreter->theInstructionList), pInstruction); // hop back
            }
            else
            {
                hr = E_FAIL;
            }
            break;

            //Pop an entry from the data stack and jump to the specified label
        case PJUMP:
            Stack_Pop(&(pinterpreter->theDataStack));
            pLabel = pInstruction->Label;
            //cache the jump target
            if(List_FindByName(&(pinterpreter->theInstructionList), pLabel))
            {
                pInstruction->theJumpTargetIndex = List_GetIndex(&(pinterpreter->theInstructionList));
                pInstruction->jumpTargetType = 1;
                List_Includes(&(pinterpreter->theInstructionList), pInstruction); // hop back
            }
            else
            {
                hr = E_FAIL;
            }
            break;

            //Jump to the end of function, infact it is return
        case JUMPR:
            pSVar1 = (ScriptVariant *)Stack_Top(&(pinterpreter->theDataStack));
            Stack_Pop(&(pinterpreter->theDataStack));
            // cache the return value
            pInstruction->theRef = pSVar1;
            pLabel = pInstruction->Label;
            //cache the jump target
            if(List_FindByName(&(pinterpreter->theInstructionList), pLabel))
            {
                pInstruction->theJumpTargetIndex = List_GetIndex(&(pinterpreter->theInstructionList));
                pInstruction->jumpTargetType = 1;
                List_Includes(&(pinterpreter->theInstructionList), pInstruction); // hop back
            }
            else
            {
                hr = E_FAIL;
            }
            break;

            //Jump if the top two ScriptVariants are equal, but only pop the topmost one
        case Branch_EQUAL:
            pLabel = pInstruction->Label;
            if (pinterpreter->theDataStack.size >= 2)
            {
                pInstruction->theRef2 = Stack_Top(&(pinterpreter->theDataStack));
                Stack_Pop(&(pinterpreter->theDataStack));
                pInstruction->theRef = Stack_Top(&(pinterpreter->theDataStack));
                //note that we do *not* pop the second value from the stack
            }
            else
            {
                hr = E_FAIL;
            }
            if(List_FindByName(&(pinterpreter->theInstructionList), pLabel))
            {
                pInstruction->theJumpTargetIndex = List_GetIndex(&(pinterpreter->theInstructionList));
                pInstruction->jumpTargetType = 1;
                List_Includes(&(pinterpreter->theInstructionList), pInstruction); // hop back
            }
            else
            {
                hr = E_FAIL;
            }
            break;

            //Jump if the top ScriptVariant resolves to false
        case Branch_FALSE:
            //Jump if the top ScriptVariant resolves to true
        case Branch_TRUE:
            //cache the reference target
            pLabel = pInstruction->Label;
            pSVar1 = Stack_Top(&(pinterpreter->theDataStack));
            pInstruction->theRef = pSVar1;
            Stack_Pop(&(pinterpreter->theDataStack));
            //cache the jump target
            if(List_FindByName(&(pinterpreter->theInstructionList), pLabel))
            {
                pInstruction->theJumpTargetIndex = List_GetIndex(&(pinterpreter->theInstructionList));
                pInstruction->jumpTargetType = 1;
                List_Includes(&(pinterpreter->theInstructionList), pInstruction); // hop back
            }
            else
            {
                hr = E_FAIL;
            }
            break;

            //Set the m_bCallCompleted flag to true so we know to stop evalutating
            //instructions
        case RET:
            break;

            //Make sure the argument count on the top of the stack matches the
            //number of arguments we have
        case CHECKARG:
            //cache the argument count
            Instruction_ConvertConstant(pInstruction);
            break;

            //This instructs the interpreter to clean one value off the stack.
        case CLEAN:
            Stack_Pop(&(pinterpreter->theDataStack));
            break;

            //This OpCode denotes an error in the instruction list
        case ERR:
            hr = E_FAIL;
            break;

            //This is a placeholder.  Don't do anything.
        case NOOP:
        case FUNCDECL:
            break;

            //This instructs the interpreter to push a symbol scope.
        case PUSH:
            StackedSymbolTable_PushScope(&(pinterpreter->theSymbolTable), NULL);
            break;

            //This instructs the interpreter to pop a symbol scope
        case POP:
            StackedSymbolTable_PopScope(&(pinterpreter->theSymbolTable));
            break;

            //Ignore IMMEDIATE and DEFFERRED instructions, since they are only used
            //to mark immediate code.
        case IMMEDIATE:
            pinterpreter->bHasImmediateCode = TRUE;
            break;
        case DEFERRED:
            break;

            //If we hit the default, then we got an unrecognized instruction
        default:
            hr = E_FAIL;

            //Report an error
            //HandleRuntimeError( pInstruction, INVALID_INSTRUCTION, this );
            break;
        }
        // if we fail, go back to normal, clear up the compile productions
        if(FAILED(hr))
        {
            printf("\nScript compile error in '%s': %s line %d, column %d\n",
                   pinterpreter->theSymbolTable.name, (pInstruction->theToken) ? pInstruction->theToken->theSource : "",
                   (pInstruction->theToken) ? pInstruction->theToken->theTextPosition.row : -1,
                   (pInstruction->theToken) ? pInstruction->theToken->theTextPosition.col : -1);
            List_Reset(&(pinterpreter->theInstructionList));
            for(i = 0; i < size; i++)
            {
                pInstruction = (Instruction *)List_Retrieve(&(pinterpreter->theInstructionList));
                if(pInstruction->theVal)
                {
                    free(pInstruction->theVal);
                }
                if(pInstruction->OpCode == CALL && pInstruction->theRefList)
                {
                    List_Clear(pInstruction->theRefList);
                    free(pInstruction->theRefList);
                }
                pInstruction->theRef = pInstruction->theRef2 = NULL;
                List_GotoNext(&(pinterpreter->theInstructionList));
            }
            List_Clear(&(pinterpreter->theInstructionList));
            pinterpreter->mainEntryIndex = -1;
            pinterpreter->clearEntryIndex = -1;
            pinterpreter->initEntryIndex = -1;
            break;
        }
        List_GotoNext(&(pinterpreter->theInstructionList));
    }
    // clear some unused properties
    List_Reset(&(pinterpreter->theInstructionList));
    size = List_GetSize(&(pinterpreter->theInstructionList));
    for(i = 0; i < size; i++)
    {
        pInstruction = (Instruction *)List_Retrieve(&(pinterpreter->theInstructionList));
        // we might not need these 2, free them to cut some memory usage
        if(pInstruction->theToken)
        {
            free(pInstruction->theToken);
            pInstruction->theToken = NULL;
        }
        if(pInstruction->Label)
        {
            free(pInstruction->Label);
            pInstruction->Label = NULL;
        }
        List_GotoNext(&(pinterpreter->theInstructionList));
    }

    // clear the import list since we no longer need it
    List_Clear(&(pinterpreter->theImportList));

    // make a solid list that can be referenced by index
    List_Solidify(&(pinterpreter->theInstructionList));
    StackedSymbolTable_Clear(&(pinterpreter->theSymbolTable));
    List_Clear(&(pinterpreter->theDataStack));
    List_Clear(&(pinterpreter->theLabelStack));

    // convert mainEntryIndex (int) to pMainEntry (Instruction**)
    if(pinterpreter->mainEntryIndex >= 0)
    {
        pinterpreter->pMainEntry = (Instruction **)(&(pinterpreter->theInstructionList.solidlist[pinterpreter->mainEntryIndex]));
    }
    else
    {
        pinterpreter->pMainEntry = NULL;
    }

    if(pinterpreter->clearEntryIndex >= 0)
    {
        pinterpreter->pClearEntry = (Instruction **)(&(pinterpreter->theInstructionList.solidlist[pinterpreter->clearEntryIndex]));
    }
    else
    {
        pinterpreter->pClearEntry = NULL;
    }

    if(pinterpreter->initEntryIndex >= 0)
    {
        pinterpreter->pInitEntry = (Instruction **)(&(pinterpreter->theInstructionList.solidlist[pinterpreter->initEntryIndex]));
    }
    else
    {
        pinterpreter->pInitEntry = NULL;
    }

    // convert theJumpTargetIndex (int) to ptheJumpTarget (Instruction**)
    for(i = 0; i < size; i++)
    {
        pInstruction = (Instruction *)(pinterpreter->theInstructionList.solidlist[i]);
        pInstruction->step = 1;
        if(i < size - 1 && !pInstruction->jumpTargetType && !pInstruction->theJumpTargetIndex)
        {
            for(j = i; j < size - 1; j++)
            {
                switch(((Instruction *)(pinterpreter->theInstructionList.solidlist[j + 1]))->OpCode)
                {
                case DATA:
                case CLEAN:
                case NOOP:
                case FUNCDECL:
                case PUSH:
                case POP:
                case CONSTINT:
                case CONSTDBL:
                case CONSTSTR:
                case CHECKARG:
                    pInstruction->step++;
                    break;
                default:
                    j = size;
                    break;
                }
            }
        }
        if(pInstruction->jumpTargetType && pInstruction->theJumpTargetIndex >= 0 && pInstruction->theJumpTargetIndex < size)
        {
            t = pInstruction->theJumpTargetIndex;
            pInstruction->ptheJumpTarget = (Instruction **) & (pinterpreter->theInstructionList.solidlist[pInstruction->theJumpTargetIndex]);
            //jump targets are always placeholders, so skip those opcode that does nothing
            for(j = t; j < size - 1; j++)
            {
                switch(pInstruction->ptheJumpTarget[1]->OpCode)
                {
                case DATA:
                case CLEAN:
                case NOOP:
                case FUNCDECL:
                case PUSH:
                case POP:
                case CONSTINT:
                case CONSTDBL:
                case CONSTSTR:
                case CHECKARG:
                    pInstruction->ptheJumpTarget++;
                    break;
                default:
                    j = size;
                    break;
                }
            }
        }
    }

#ifdef DC
    /* compat: el programa compilado se compacta en UN solo bloque: valores de las instrucciones,
       listas de parametros de las llamadas y las instrucciones sin los campos de compilacion
       (INSTRUCTION_RT_SIZE). Antes eran miles de malloc sueltos (cabecera y redondeo en cada uno, y el
       monton troceado). Las instrucciones solo se usan a traves de solidlist; los valores, desde
       theVal/theRef/theRef2 y las listas de parametros de este mismo programa: se recolocan con una tabla
       de direcciones viejas -> nuevas. Lo que apunte fuera (valores de un #import) no se toca. */
    if(SUCCEEDED(hr) && size > 0 && pinterpreter->theInstructionList.solidlist && !pinterpreter->compat_slab)
    {
        compat_compact_program(pinterpreter, size);
    }
#endif

    return hr;
}


/******************************************************************************
*  EvalInstruction -- This method evaluates a single byte-code instruction.
*  Parameters: none
*  Returns: S_OK
*           E_FAIL
******************************************************************************/
HRESULT Interpreter_EvalInstruction(Interpreter *pinterpreter)
{
    HRESULT hr = S_OK;
    //Retrieve the current instruction from the list
    Instruction *pInstruction;
    Instruction *currentCall;
    Instruction *returnEntry;

    if((pInstruction = *((Instruction **)pinterpreter->pCurrentInstruction)))
    {

        //The OpCode will tell us what operation to perform.
        switch( pInstruction->OpCode )
        {
            //Push a constant string
        case CONSTSTR:
            //Push a constant double
        case CONSTDBL:
            //Push a constant integer
        case CONSTINT:
            break;

            //Load a value into the data stack
        case LOAD:
            ScriptVariant_Copy(pInstruction->theVal, pInstruction->theRef);
            break;

            //Save a value from the data stack
        case SAVE:
            ScriptVariant_Copy(pInstruction->theRef, pInstruction->theRef2);
            break;

            //use the UNARYOP macro to do an AutoIncrement
        case INC:
            UNARYOP(ScriptVariant_Inc_Op);
            break;

            //use the UNARYOP macro to do an AutoDecrement
        case DEC:
            UNARYOP(ScriptVariant_Dec_Op);
            break;

            //use the UNARYOP macro to do a unary plus
        case POS:
            UNARYOP(ScriptVariant_Pos);
            break;

            //use the UNARYOP macro to do a unary minus
        case NEG:
            UNARYOP(ScriptVariant_Neg);
            break;

            //use the UNARYOP macro to do a logical not
        case NOT:
            UNARYOP(ScriptVariant_Boolean_Not);
            break;

            //Use the BINARYOP macro to do a multipy
        case MUL:
            BINARYOP(ScriptVariant_Mul);
            break;

            //Use the BINARYOP macro to do a divide
        case DIV:
            BINARYOP(ScriptVariant_Div);
            break;

            //Use the BINARYOP macro to do a mod
        case MOD:
            BINARYOP(ScriptVariant_Mod);
            break;

            //Use the BINARYOP macro to do an add
        case ADD:
            BINARYOP(ScriptVariant_Add);
            break;

            //Use the BINARYOP macro to do a subtract
        case SUB:
            BINARYOP(ScriptVariant_Sub);
            break;

            //Use the BINARYOP macro to do a left shift
        case SHL:
            BINARYOP(ScriptVariant_Shl);
            break;

            //Use the BINARYOP macro to do a right shift
        case SHR:
            BINARYOP(ScriptVariant_Shr);
            break;

            //Use the BINARYOP macro to do a greater than- equal
        case GE:
            BINARYOP(ScriptVariant_Ge);
            break;

            //Use the BINARYOP macro to do a less than- equal
        case LE:
            BINARYOP(ScriptVariant_Le);
            break;

            //Use the BINARYOP macro to do a less than
        case LT:
            BINARYOP(ScriptVariant_Lt);
            break;

            //Use the BINARYOP macro to do a greater than
        case GT:
            BINARYOP(ScriptVariant_Gt);
            break;

            //Use the BINARYOP macro to do an equality
        case EQ:
            BINARYOP(ScriptVariant_Eq);
            break;

            //Use the BINARYOP macro to do a not-equal
        case NE:
            BINARYOP(ScriptVariant_Ne);
            break;

            //Use the BINARYOP macro to do a logical OR
        case OR:
            BINARYOP(ScriptVariant_Or);
            break;

            //Use the BINARYOP macro to do a logical AND
        case AND:
            BINARYOP(ScriptVariant_And);
            break;

            //Use the BINARYOP macro to do a bitwise OR
        case BIT_OR:
            BINARYOP(ScriptVariant_Bit_Or);
            break;

            //Use the BINARYOP macro to do a bitwise XOR
        case XOR:
            BINARYOP(ScriptVariant_Xor);
            break;

            //Use the BINARYOP macro to do a bitwise AND
        case BIT_AND:
            BINARYOP(ScriptVariant_Bit_And);
            break;

            //Create a new CSymbol and add it to the symbol table
        case DATA:
            //again, we dont have to define anything if compiled
            break;

            //Create a new CSymbol from a value on the stack and add it to the
            //symbol table.
        case PARAM:
            //copy value from the cached parameter
            //assert(pinterpreter->pCurrentCall);
            currentCall = *(pinterpreter->pCurrentCall);
            if(List_GetSize(currentCall->theRefList) <= currentCall->theRefList->index)
            {
                ScriptVariant_Clear(pInstruction->theVal);
            }
            else
            {
                ScriptVariant_Copy(pInstruction->theVal, (ScriptVariant *)(currentCall->theRefList->solidlist[currentCall->theRefList->index]));
            }
            currentCall->theRefList->index++;
            break;

            //Call the specified method, and pass in a ScriptVariant* to receive the
            //return value.  If it's not NULL, then push it onto the data stack.
        case CALL:
            pInstruction->theRefList->index = 0;
            hr = Interpreter_Call(pinterpreter);
            //Reset the m_bCallCompleted flag back to false
            //pinterpreter->bCallCompleted = FALSE;
            break;

            // return
        case JUMPR:
            pinterpreter->pReturnEntry = pinterpreter->pCurrentInstruction;
            pinterpreter->pCurrentInstruction = pInstruction->ptheJumpTarget;
            break;

            //Jump to the specified label
        case JUMP:
        case PJUMP:
            pinterpreter->pCurrentInstruction = pInstruction->ptheJumpTarget;
            break;

            //Jump if the top two ScriptVariants are equal
        case Branch_EQUAL:
            if(ScriptVariant_Eq(pInstruction->theRef, pInstruction->theRef2)->lVal)
            {
                pinterpreter->pCurrentInstruction = pInstruction->ptheJumpTarget;
            }
            break;

            //Jump if the top ScriptVariant resolves to false
        case Branch_FALSE:
            if(!ScriptVariant_IsTrue(pInstruction->theRef))
            {
                pinterpreter->pCurrentInstruction = pInstruction->ptheJumpTarget;
            }
            break;

            //Jump if the top ScriptVariant resolves to true
        case Branch_TRUE:
            if(ScriptVariant_IsTrue(pInstruction->theRef))
            {
                pinterpreter->pCurrentInstruction = pInstruction->ptheJumpTarget;
            }
            break;

            //Set the m_bCallCompleted flag to true so we know to stop evalutating
            //instructions
        case RET:
            if(pinterpreter->pReturnEntry)
            {
                returnEntry = *(pinterpreter->pReturnEntry);
                if(returnEntry->theRef && pinterpreter->pCurrentCall)
                {
                    currentCall = *(pinterpreter->pCurrentCall);
                    ScriptVariant_Copy(currentCall->theVal, returnEntry->theRef);
                }
            }
            pinterpreter->pReturnEntry = NULL;
            pinterpreter->bCallCompleted = TRUE;
            break;

            //Make sure the argument count on the top of the stack matches the
            //number of arguments we have
        case CHECKARG:
            /*
            if(pinterpreter->pCurrentCall)
            {
            	currentCall = *(pinterpreter->pCurrentCall);
            	if(pInstruction->theVal->lVal != currentCall->theRef->lVal)
            	{
            		printf("Runtime error: argument count(%d) doesn't match, check your function call: %s.\n", (int)pInstruction->theVal->lVal, currentCall->Label);
            		hr = E_FAIL;
            	}
            }*/
            break;

            //This instructs the interpreter to clean one value off the stack.
        case CLEAN:
            break;

            //This OpCode denotes an error in the instruction list
        case ERR:
            hr = E_FAIL;
            break;

            //This is a placeholder.  Don't do anything.
        case NOOP:
        case FUNCDECL:
            break;

            //This instructs the interpreter to push a symbol scope.
        case PUSH:
            break;

            //This instructs the interpreter to pop a symbol scope
        case POP:
            break;

            //Ignore IMMEDIATE and DEFFERRED instructions, since they are only used
            //to mark immediate code.
        case IMMEDIATE:
        case DEFERRED:
            break;

            //If we hit the default, then we got an unrecognized instruction
        default:
            printf("\nUn-handled OpCode: %d\n", pInstruction->OpCode);
            hr = E_FAIL;

            //Report an error
            //HandleRuntimeError( pInstruction, INVALID_INSTRUCTION, this );
            break;
        }
        //Increment the instruction list
        pinterpreter->pCurrentInstruction += pInstruction->step;
    }

    //return the result of this token evaluation
    return hr;
}

/******************************************************************************
*  OutputPCode -- This method creates a new text file called <fileName>.txt
*                 that contains a pseudo-assembly representation of the PCode
*                 stored in this CInterpreter object.  The file cannot be read
*                 back into the interpreter.  It is created for debugging
*                 purposes only.
*  Parameters: fileName -- an LPCSTR containing the name of the file to
*                          store the pseudo-assembly code in.  An LPCSTR is
*                          used for consistency with the rest of the engine.
*  Returns: none
******************************************************************************/
void Interpreter_OutputPCode(Interpreter *pinterpreter, LPCSTR fileName )
{
    FILE *instStream = NULL;
    Instruction *pInstruction = NULL;
    LPCSTR pLabel = NULL;
    int i, size;
    //Declare and initialize some string buffers.
    static char buffer[256];
    static char pStr[256];

    //If the fileName is "", then substitute "Main".
    if (!strcmp( fileName, "" ))
    {
        strcpy( buffer, "Main" );
    }
    else
    {
        strcpy(buffer, fileName);
    }

    //Add ".txt" to the end of the names so the files get created right
    strcat( buffer, ".txt" );

    //Open an output stream for the productions enumeration.
    instStream = fopen(buffer, "w");
    if (!instStream)
    {
        return;
    }

    //Iterate through the list of instructions
    FOREACH( pinterpreter->theInstructionList,
             //Get the next CInstruction
             pInstruction = (Instruction *)List_Retrieve(&(pinterpreter->theInstructionList));

             //Re-initialize the buffers
             memset(buffer, 0, 256 );

             //If this instruction has a label, then get it and write it to the output
             //buffer
             pLabel = List_GetName(&(pinterpreter->theInstructionList));
             if (pLabel != NULL)
             strcpy(buffer, pLabel);
             strcat( buffer, "\t" );

             //Get the pseudo-assembly representation of the CInstruction and concat
             //it onto the output buffer
             Instruction_ToString(pInstruction, pStr);
             strcat( buffer, pStr );

             strcat( buffer, "\n");

             //Write the output buffer to the output stream
             fprintf(instStream, "%s", buffer);
           );
    //Close the output stream
    fclose(instStream);
}

/******************************************************************************
*  Reset -- This method resets the interpreter.
*  Parameters: none
*  Returns: none
******************************************************************************/
void Interpreter_Reset(Interpreter *pinterpreter)
{
    pinterpreter->pCurrentCall = NULL;
    pinterpreter->pReturnEntry = NULL;
    pinterpreter->pCurrentInstruction = NULL;
    //Reset the main flag
    pinterpreter->bMainCompleted = FALSE;
    pinterpreter->bReset = TRUE;
    pinterpreter->bCallCompleted = FALSE;
}

