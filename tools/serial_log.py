#!/usr/bin/env python3
# 串口日志：支持设备中途重新枚举（自动重开），固定别名 /dev/tty3861
import serial, sys, time

port = sys.argv[1] if len(sys.argv) > 1 else '/dev/tty3861'
baud = int(sys.argv[2]) if len(sys.argv) > 2 else 115200
out = sys.argv[3] if len(sys.argv) > 3 else '/tmp/serial.log'
dur = float(sys.argv[4]) if len(sys.argv) > 4 else 90

f = open(out, 'ab', buffering=0)
f.write(b'\n===== capture start %s =====\n' % time.strftime('%H:%M:%S').encode())
s = None
t0 = time.time()

def log(msg):
    f.write(('\n===== %s =====\n' % msg).encode())

while time.time() - t0 < dur:
    if s is None:
        try:
            s = serial.Serial(port, baud, timeout=0.1)
            log('port opened ' + port)
        except Exception:
            time.sleep(0.3)
            continue
    try:
        d = s.read(4096)
        if d:
            f.write(d)
            sys.stdout.write(d.decode('utf-8', 'replace'))
            sys.stdout.flush()
    except Exception as e:
        log('port lost: %s' % e)
        try:
            s.close()
        except Exception:
            pass
        s = None
        time.sleep(0.3)

if s is not None:
    try:
        s.close()
    except Exception:
        pass
f.close()
print('\n===== capture end =====')
