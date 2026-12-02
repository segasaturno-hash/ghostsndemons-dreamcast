/*
 * OpenBOR - http://www.chronocrash.com
 * -----------------------------------------------------------------------
 * All rights reserved, see LICENSE in OpenBOR root for details.
 *
 * Copyright (c) 2004 - 2013 OpenBOR Team
 */

#ifndef INSTRUCTION_H
#define INSTRUCTION_H
#include "depends.h"
#include "Lexer.h"
#include "List.h"
#include "ScriptVariant.h"

typedef LPSTR Label;

typedef enum OpCode { CONSTSTR, CONSTDBL, CONSTINT, LOAD, SAVE, INC, DEC, FIELD, CALL, POS, NEG,
                      NOT, MUL, DIV, MOD, ERR, ADD, SUB, SHL, SHR, JUMP, PJUMP, GE, LE, LT, GT, EQ, NE, OR, AND,
                      BIT_OR, XOR, BIT_AND, NOOP, PUSH, POP, Branch_FALSE, Branch_TRUE, Branch_EQUAL, DATA, PARAM,
                      IMMEDIATE, DEFERRED, RET, CHECKARG, CLEAN, JUMPR, FUNCDECL, OPCODE_END
                    } OpCode;

typedef struct Instruction
{
    /* compat DC: campos pequenos (antes 3 x unsigned) para ahorrar RAM por instruccion */
    unsigned char OpCode;
    unsigned char jumpTargetType;
    unsigned short step;
    ScriptVariant *theVal;
    ScriptVariant *theRef;
    /* compat DC: theRefList solo lo usa CALL y theRef2 nunca CALL: comparten sitio (4 bytes menos por
       instruccion). Quien mire theRefList debe comprobar antes que OpCode == CALL. */
    union
    {
        ScriptVariant *theRef2;
        List *theRefList;
    };
    HRESULT (*functionRef)(ScriptVariant **, ScriptVariant **, int);
    union
    {
        int theJumpTargetIndex;
        struct Instruction **ptheJumpTarget;
        //struct Instruction* theJumpTarget;
    };
    /* compat DC: solo para compilar. Van al final: tras compilar, cada instruccion se copia a un bloque
       compacto SIN estos dos campos (INSTRUCTION_RT_SIZE bytes); en ese bloque no se deben leer. */
    Token *theToken;
    CHAR *Label;//[MAX_STR_LEN+1];
} Instruction;

#define INSTRUCTION_RT_SIZE (offsetof(Instruction, theToken))
/* limpia una instruccion del bloque compacto (sus valores y listas estan dentro del bloque) */
void Instruction_ClearCompact(Instruction *pins);


void Instruction_InitViaToken(Instruction *pins, OpCode code, Token *pToken );
void Instruction_InitViaLabel(Instruction *pins, OpCode code, LPCSTR label );
void Instruction_Init(Instruction *pins);
void Instruction_Clear(Instruction *pins);

void Instruction_NewData(Instruction *pins);
void Instruction_ConvertConstant(Instruction *pins);

void Instruction_ToString(Instruction *pins, LPSTR strRep);
#endif
