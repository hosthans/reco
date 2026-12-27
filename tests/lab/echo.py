import hashlib, os, socket, sys, threading
MARK = b"RECO-PLAINTEXT-MARKER"
SIZE = 20_000_000
if sys.argv[1] == "server":
    s = socket.create_server(("10.77.0.1", 3389))
    c, _ = s.accept()
    while data := c.recv(65536):
        c.sendall(data)
else:
    c = socket.create_connection(("10.77.0.1", 3389), timeout=10)
    block = (MARK + os.urandom(43)) * 1024
    payload = (block * (SIZE // len(block) + 1))[:SIZE]
    threading.Thread(target=lambda: (c.sendall(payload), c.shutdown(socket.SHUT_WR)), daemon=True).start()
    got = hashlib.sha256()
    n = 0
    while data := c.recv(65536):
        got.update(data)
        n += len(data)
    sys.exit(0 if n == SIZE and got.digest() == hashlib.sha256(payload).digest() else 1)
