"""mhactl.py - talk to an openMHA server over TCP (default 127.0.0.1:33337, forwarded from the QNX VM).
Usage: python mhactl.py "io.alsa_start_counter?" "cmd=quit" ...   (each argument is one openMHA command)
"""
import socket, sys

def mha(cmds, host="127.0.0.1", port=33337, timeout=10):
    out = []
    with socket.create_connection((host, port), timeout=timeout) as s:
        f = s.makefile("rwb")
        for c in cmds:
            f.write((c + "\n").encode()); f.flush()
            lines = []
            while True:
                line = f.readline().decode(errors="replace")
                if not line: break
                line = line.rstrip("\r\n")
                if line.startswith("(MHA:"):   # reply terminator: (MHA:success) or (MHA:failure)
                    lines.append(line); break
                lines.append(line)
            out.append((c, lines))
    return out

if __name__ == "__main__":
    for c, lines in mha(sys.argv[1:]):
        print(c, "->", " | ".join(l for l in lines if l))
