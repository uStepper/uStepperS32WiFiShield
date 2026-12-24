import sys, time
sys.path.insert(0, 'tools/bench')
from test_rs485 import Master
m = Master()
try:
    rsp = m.cmd('R 1 0 8')
    print('setup-mode RS485 response:', rsp)
    assert rsp == 'RSP TIMEOUT', 'RS485 must be silent in open setup mode'
    print('SETUP-MODE RS485 SILENCE PASSED')
finally:
    m.close()
