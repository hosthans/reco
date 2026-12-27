import hashlib, os, socket, sys, threading
MARK = b"RECO-PLAINTEXT-MARKER"
ADDRESS = (sys.argv[2] if len(sys.argv) > 2 else "10.77.0.1", int(sys.argv[3]) if len(sys.argv) > 3 else 3389)
SIZE = 20_000_000
if sys.argv[1] == "server":
    s = socket.create_server(ADDRESS)
    c, _ = s.accept()
    while data := c.recv(65536):
        c.sendall(data)
else:
    c = socket.create_connection(ADDRESS, timeout=10)
    block = (MARK + os.urandom(43)) * 1024
    payload = (block * (SIZE // len(block) + 1))[:SIZE]
    threading.Thread(target=lambda: (c.sendall(payload), c.shutdown(socket.SHUT_WR)), daemon=True).start()
    got = hashlib.sha256()
    n = 0
    while data := c.recv(65536):
        got.update(data)
        n += len(data)
    sys.exit(0 if n == SIZE and got.digest() == hashlib.sha256(payload).digest() else 1)
