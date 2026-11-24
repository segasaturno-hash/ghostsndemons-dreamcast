"""Dreamcast (PVR): la pantalla de software solo se convierte y sube si algo dibujo en ella fuera de la
cola de sprites. Marca dc_overlay_dirty en clearscreen/copyscreen/putscreen/screen_printf.
Uso: patch_overlaydirty.py <dir engine>"""
import sys, os
eng = sys.argv[1]
mark = '#ifdef DC\n    { extern int dc_overlay_dirty; dc_overlay_dirty = 1; }\n#endif\n'
for rel, sigs in (('source/gamelib/screen.c', ['void copyscreen(s_screen *dest, s_screen *src)\n{\n',
                                               'void clearscreen(s_screen *s)\n{\n',
                                               'void putscreen(s_screen *dest, s_screen *src, int x, int y, s_drawmethod *drawmethod)\n{\n']),
                  ('source/gamelib/font.c', ['void screen_printf(s_screen *screen, int x, int y, int which, char *format, ...)\n{\n'])):
    p = os.path.join(eng, rel)
    s = open(p, encoding='latin-1').read()
    if 'dc_overlay_dirty' in s:
        print(rel, 'ya'); continue
    for sig in sigs:
        assert s.count(sig) == 1, sig
        if sig.startswith('void clearscreen'):
            old = '    memset(s->data, 0, s->width * s->height * pixelbytes[(int)s->pixelformat]);\n}\n'
            assert s.count(old) == 1
            s = s.replace(old, old[:-2] + mark + '}\n')
            continue
        i = s.index(sig) + len(sig)
        # tras las declaraciones: buscar la primera linea en blanco despues de la llave
        j = s.find('\n\n', i)
        s = s[:j + 1] + mark + s[j + 1:]
    open(p, 'w', encoding='latin-1').write(s)
    print(rel, 'ok')
