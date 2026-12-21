#!/usr/bin/env python3
"""TV Miracast simulada: negocia o RTSP em 127.0.0.1:7236 e grava o MPEG-TS recebido.
Uso: tv_miracast_simulada.py saida.ts [segundos]   (rode o programa com TRANSMITIR_TESTE_MIRACAST=15)"""
import re, socket, sys, time
fim = time.time() + float(sys.argv[2] if len(sys.argv) > 2 else 8) + 5
for _ in range(50):
    try: s = socket.create_connection(('127.0.0.1', 7236)); break
    except OSError: time.sleep(.1)
u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); u.bind(('127.0.0.1', 0)); porta = u.getsockname()[1]; u.settimeout(.2)
buf = b''; seq = 100
def msg():
    global buf
    while b'\r\n\r\n' not in buf:
        d = s.recv(4096)
        if not d: raise EOFError
        buf += d
    c, buf = buf.split(b'\r\n\r\n', 1); m = re.search(rb'(?i)content-length: *(\d+)', c); n = int(m[1]) if m else 0
    while len(buf) < n: buf += s.recv(4096)
    b, buf = buf[:n], buf[n:]
    return c.decode(), b.decode()
def pede(m, uri, x=''):
    global seq; seq += 1; s.sendall(f'{m} {uri} RTSP/1.0\r\nCSeq: {seq}\r\n{x}\r\n'.encode())
def ok(c, b=''):
    n = re.search(r'(?i)cseq: *(\d+)', c)[1]; s.sendall(f'RTSP/1.0 200 OK\r\nCSeq: {n}\r\nContent-Length: {len(b)}\r\n\r\n{b}'.encode())
url = ''; est = 0
while True:
    c, b = msg(); l = c.split('\r\n')[0]; print(l, '|', b.replace('\r\n', ' ; '))
    if l.startswith('OPTIONS'): ok(c); pede('OPTIONS', '*', 'Require: org.wfa.wfd1.0\r\n')
    elif l.startswith('GET_PARAMETER'):
        ok(c, 'wfd_audio_codecs: LPCM 00000003 00, AAC 00000001 00\r\nwfd_video_formats: 40 00 01 10 000001e3 0f3fffff 00000fff 00 0000 00c8 01 none none\r\n'
              f'wfd_client_rtp_ports: RTP/AVP/UDP;unicast {porta} 0 mode=play\r\n')
    elif l.startswith('SET_PARAMETER'):
        ok(c); m = re.search(r'presentation_URL: (\S+)', b); url = m[1] if m else url
        if 'SETUP' in b: pede('SETUP', url, f'Transport: RTP/AVP/UDP;unicast;client_port={porta}\r\n'); est = 1
    elif l.startswith('RTSP') and est == 1: pede('PLAY', url, 'Session: 1\r\n'); est = 2
    elif l.startswith('RTSP') and est == 2: break
r = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); r.bind(('127.0.0.1', porta + 1)); r.setblocking(False); srs = 0; proximo = 0; origem = set()
n = perdas = 0; ant = None; out = open(sys.argv[1], 'wb'); fim = time.time() + float(sys.argv[2] if len(sys.argv) > 2 else 8)
pedidos = [time.time() + 1.5, time.time() + 3.25]
while time.time() < fim:
    if pedidos and time.time() > pedidos[0]: # como a Samsung: pede quadro-chave; o 2º vai sem Content-Length
        pedidos.pop(0); pede('SET_PARAMETER', url, 'Content-Length: 17\r\n' if pedidos else ''); s.sendall(b'wfd_idr_request\r\n')
        print('pedido de quadro-chave após o pacote', n)
    try: x = r.recv(500); srs += x[1] == 200
    except BlockingIOError: pass
    if n and time.time() > proximo: # relatório de recepção (RR), como a Samsung
        proximo = time.time() + 5; r.sendto(bytes([0x81, 201, 0, 7]) + b'TV__' + d[8:12] + bytes(4) + bytes([0, 0]) + d[2:4] + (180).to_bytes(4, 'big') + bytes(8), ('127.0.0.1', 19001))
    try: d, o = u.recvfrom(3000); origem.add(o[1])
    except TimeoutError: continue
    q = int.from_bytes(d[2:4], 'big'); perdas += ant is not None and q != (ant + 1) & 65535; ant = q; n += 1; out.write(d[12:])
print('pacotes RTP', n, 'saltos', perdas, '| porta de origem', origem, '| relatórios SR recebidos', srs)
