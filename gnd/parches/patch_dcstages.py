"""Dreamcast: imprime el uso del monton (mallinfo) entre los pasos de startup()."""
import sys, os
p = os.path.join(sys.argv[1], 'openbor.c')
s = open(p, encoding='latin-1').read()
if 'DCSTAGE(' in s:
    print('ya aplicado'); sys.exit(0)
s = s.replace('void startup()\n{', '''#if DC
#include <malloc.h>
#define DCSTAGE(t) do { struct mallinfo _m = mallinfo(); printf("DCSTAGE %-26s en uso %8d  libre dentro %8d\\n", t, _m.uordblks, _m.fordblks); } while(0)
#else
#define DCSTAGE(t) do { } while(0)
#endif
void startup()
{''', 1)
pairs = [
    ('    printf("Loading menu.txt.............\\t");\n', '    DCSTAGE("tras video");\n    printf("Loading menu.txt.............\\t");\n'),
    ('    printf("Timer init...................\\t");\n', '    DCSTAGE("tras menu y fuentes");\n    printf("Timer init...................\\t");\n'),
    ('    printf("Loading sprites..............\\t");\n', '    DCSTAGE("tras sonido");\n    printf("Loading sprites..............\\t");\n'),
    ('    printf("Loading level order..........\\t");\n', '    DCSTAGE("tras sprites especiales");\n    printf("Loading level order..........\\t");\n'),
    ('    printf("Loading scripts..............\\t");\n', '    DCSTAGE("antes de scripts");\n    printf("Loading scripts..............\\t");\n'),
    ('    printf("Loading models...............\\n\\n");\n', '    DCSTAGE("tras scripts");\n    printf("Loading models...............\\n\\n");\n'),
    ('    printf("Object engine init...........\\t");\n', '    DCSTAGE("tras modelos");\n    printf("Object engine init...........\\t");\n'),
    ('    printf("Input init...................\\t");\n', '    DCSTAGE("tras entidades");\n    printf("Input init...................\\t");\n'),
    ('    printf("Save settings so far........\\t");\n', '    DCSTAGE("tras tablas de mezcla");\n    printf("Save settings so far........\\t");\n'),
]
for a, b in pairs:
    if s.count(a) != 1:
        print('AVISO: no encuentro', a.strip()); continue
    s = s.replace(a, b)
open(p, 'w', encoding='latin-1').write(s)
print('aplicado')
