"""Compatibilidad con mods de builds antiguas (p. ej. 2397): vuelve a registrar
changebglayerproperty(idx, prop, val) y changefglayerproperty(idx, prop, val) como
alias de changelayerproperty("bglayer"/"fglayer", idx, prop, val).
Uso: patch_layeralias.py <dir engine>   (idempotente)"""
import sys, os

eng = sys.argv[1]
c = os.path.join(eng, 'openborscript.c')
h = os.path.join(eng, 'openborscript.h')
src = open(c, encoding='latin-1').read()

# 0) propiedad de nivel "rock" (builds antiguas) = "rocking"
if 'compat-2397: rock' not in src:
    mp = '''    MAPSTRINGS(varlist[0], proplist, _lp_the_end,
               "Level property '%s' is not supported.\\n");
'''
    assert src.count(mp) == 1, 'no encuentro MAPSTRINGS de levelproperty'
    src = src.replace(mp, '''    /* compat-2397: rock -> rocking (nombre antiguo de la propiedad) */
    if(varlist[0]->vt == VT_STR && stricmp((char *)StrCache_Get(varlist[0]->strVal), "rock") == 0)
    {
        ScriptVariant_ChangeType(varlist[0], VT_INTEGER);
        varlist[0]->lVal = _lp_rocking;
    }
''' + mp)
    open(c, 'w', encoding='latin-1').write(src)
    print('alias rock aplicado')

if 'openbor_changebglayerproperty' in src:
    print('alias de capas ya aplicado'); sys.exit(0)

alias = r'''

// ===== alias de compatibilidad (builds antiguas): change[bf]glayerproperty(idx, prop, val) =====
static HRESULT _changelayerproperty_alias(int type, const char *name, ScriptVariant **varlist, ScriptVariant **pretvar, int paramCount)
{
    ScriptVariant tvar;
    ScriptVariant *args[4];
    *pretvar = NULL;
    if(paramCount < 3)
    {
        printf("Function %s must have 3 parameters: index, propertyname and value\n", name);
        return E_FAIL;
    }
    ScriptVariant_Init(&tvar);
    ScriptVariant_ChangeType(&tvar, VT_INTEGER);
    tvar.lVal = type;
    args[0] = &tvar;
    args[1] = varlist[0];
    args[2] = varlist[1];
    args[3] = varlist[2];
    return openbor_changelayerproperty(args, pretvar, 4);
}

HRESULT openbor_changebglayerproperty(ScriptVariant **varlist , ScriptVariant **pretvar, int paramCount)
{
    return _changelayerproperty_alias(_glt_bglayer, "changebglayerproperty", varlist, pretvar, paramCount);
}

HRESULT openbor_changefglayerproperty(ScriptVariant **varlist , ScriptVariant **pretvar, int paramCount)
{
    return _changelayerproperty_alias(_glt_fglayer, "changefglayerproperty", varlist, pretvar, paramCount);
}
'''

# 1) definicion tras el final de openbor_changelayerproperty
key = 'chglayerproperty_error3:\n    printf("Layer property not understood or bad value.\\n");\n    return E_FAIL;\n}\n'
assert src.count(key) == 1, 'no encuentro el final de openbor_changelayerproperty'
src = src.replace(key, key + alias)

# 2) registro en la lista de funciones
reg = '''    List_InsertAfter(&theFunctionList,
                     (void *)openbor_changelayerproperty, "changelayerproperty");
'''
assert src.count(reg) == 1, 'no encuentro el registro de changelayerproperty'
src = src.replace(reg, reg + '''    List_InsertAfter(&theFunctionList,
                     (void *)openbor_changebglayerproperty, "changebglayerproperty");
    List_InsertAfter(&theFunctionList,
                     (void *)openbor_changefglayerproperty, "changefglayerproperty");
''')

# 3) nombre para mensajes de error
nm = '''    else if (functionRef == ((void *)openbor_changelayerproperty))
    {
        return "changelayerproperty";
    }
'''
assert src.count(nm) == 1
src = src.replace(nm, nm + '''    else if (functionRef == ((void *)openbor_changebglayerproperty))
    {
        return "changebglayerproperty";
    }
    else if (functionRef == ((void *)openbor_changefglayerproperty))
    {
        return "changefglayerproperty";
    }
''')
open(c, 'w', encoding='latin-1').write(src)

hs = open(h, encoding='latin-1').read()
proto = 'HRESULT openbor_changelayerproperty(ScriptVariant **varlist , ScriptVariant **pretvar, int paramCount);\n'
assert hs.count(proto) == 1
hs = hs.replace(proto, proto +
    'HRESULT openbor_changebglayerproperty(ScriptVariant **varlist , ScriptVariant **pretvar, int paramCount);\n'
    'HRESULT openbor_changefglayerproperty(ScriptVariant **varlist , ScriptVariant **pretvar, int paramCount);\n')
open(h, 'w', encoding='latin-1').write(hs)
print('aplicado en', eng)
