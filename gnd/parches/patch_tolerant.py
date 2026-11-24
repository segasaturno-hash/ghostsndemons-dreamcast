"""Compatibilidad 2397: en la 4111 cualquier funcion de script que devuelve error apaga el
motor ("There's an exception while executing script"). La 2397 lo toleraba (p. ej. GnD llama a
changelevelproperty("camerazoffset", getglobalvar("camdef")) con camdef vacio).
Aqui el error se registra (maximo 5 veces por funcion) y la ejecucion sigue.
Uso: patch_tolerant.py <dir engine>"""
import sys, os
p = os.path.join(sys.argv[1], 'source', 'scriptlib', 'Interpreter.c')
s = open(p, encoding='latin-1').read()
if 'compat-2397 tolerante' in s:
    print('ya aplicado'); sys.exit(0)
old = '''        if(FAILED(hr))
        {
            List_Includes(pinterpreter->ptheFunctionList, currentCall->functionRef);
            printf("Script function '%s' returned an exception, check the manual for details.\\n", List_GetName(pinterpreter->ptheFunctionList));'''
assert s.count(old) == 1, 'no encuentro el bloque de excepcion'
new = '''        if(FAILED(hr))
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
            printf("Script function '%s' returned an exception (ignorada, compat 2397).\\n", List_GetName(pinterpreter->ptheFunctionList));'''
s = s.replace(old, new)
old2 = '''                printf(" \\n ");
            }

        }
    }
    else
    {
        hr = E_FAIL;
        goto endcall;
    }'''
assert s.count(old2) == 1, 'no encuentro el final del bloque'
s = s.replace(old2, '''                printf(" \\n ");
            }
compat_tolerated:
            ;
        }
    }
    else
    {
        hr = E_FAIL;
        goto endcall;
    }''')
open(p, 'w', encoding='latin-1').write(s)
print('aplicado en', p)
