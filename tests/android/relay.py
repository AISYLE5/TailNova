"""Guard duplex relay with an actual AF_UNIX socketpair and blocked upload."""
import pathlib
import socket
import subprocess
import tempfile
import threading
import time

SOURCE = pathlib.Path(__file__).resolve().parents[2] / "android/guard/guard.cpp"

def main():
    with tempfile.TemporaryDirectory(prefix="tailnova-relay-") as tmp:
        root = pathlib.Path(tmp)
        cpp = root / "fixture.cpp"
        cpp.write_text('#define main guard_main\n#include "' + str(SOURCE) + '"\n#undef main\n'
                       'int main(int argc,char** argv){return relayDuplex(atoi(argv[1]),"file");}\n')
        exe = root / "fixture"
        subprocess.run(["g++", "-std=c++20", "-Wall", "-Werror", str(cpp), "-o", str(exe)], check=True)
        peer, relay = socket.socketpair()
        with peer, relay:
            relay.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 4096)
            with subprocess.Popen([str(exe), str(relay.fileno())], pass_fds=(relay.fileno(),),
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc:
                relay.close()
                upload = threading.Thread(target=lambda: write_upload(proc.stdin), daemon=True)
                upload.start()
                time.sleep(.15)  # saturate the upload direction without reading peer
                peer.sendall(b"progress 123\n")
                import select
                assert select.select([proc.stdout], [], [], 2)[0], "progress blocked behind upload"
                assert proc.stdout.readline() == b"progress 123\n"
                peer.shutdown(socket.SHUT_RD)
                peer.sendall(b"rejected\n")
                peer.shutdown(socket.SHUT_WR)
                assert select.select([proc.stdout], [], [], 2)[0], "terminal blocked behind upload"
                assert proc.stdout.readline() == b"rejected\n"
                assert proc.wait(timeout=2) == 0
                upload.join(2)
        print("PASS guard duplex backpressure and terminal")

def write_upload(pipe):
    try:
        pipe.write(b'x' * (2 * 1024 * 1024))
        pipe.close()
    except BrokenPipeError:
        pass

if __name__ == "__main__":
    main()
