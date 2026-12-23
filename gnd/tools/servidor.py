#!/usr/bin/env python3
"""Servidor local SOLO para probar la pagina del generador: sirve ~/borc/generador y acepta PUT /sube/<nombre>,
que guarda en prueba/salida/ (asi se puede comprobar en disco lo que ha generado el navegador)."""
import os, sys, http.server, functools

RAIZ = os.path.expanduser('~/borc/generador')


class H(http.server.SimpleHTTPRequestHandler):
    def do_PUT(self):
        if not self.path.startswith('/sube/'):
            self.send_error(404); return
        dest = os.path.join(RAIZ, 'prueba', 'salida', os.path.basename(self.path))
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        left = int(self.headers.get('Content-Length', 0))
        with open(dest, 'wb') as f:
            while left:
                b = self.rfile.read(min(left, 1 << 20))
                if not b:
                    break
                f.write(b); left -= len(b)
        self.send_response(200); self.send_header('Content-Length', '2'); self.end_headers(); self.wfile.write(b'ok')

    def log_message(self, *a):
        pass


http.server.ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1]) if len(sys.argv) > 1 else 8765),
                                functools.partial(H, directory=RAIZ)).serve_forever()
