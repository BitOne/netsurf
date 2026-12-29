run
python
import gdb
def do(c):
    try: print('>>', c); gdb.execute(c)
    except Exception as e: print('ERR', e)
f = gdb.newest_frame()
while f and f.name() != 'host_flush': f = f.older()
f.select()
for c in ('info locals', 'info registers ebx esi edi ebp', 'print c->bw','print c->jsthread','print c->base.status','print *c->jsthread','print *(struct browser_window **)($esp+0x1c)','print **(struct browser_window **)($esp+0x1c)'): do(c)
end
