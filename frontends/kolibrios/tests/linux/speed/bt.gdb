set pagination off
set confirm off
handle SIGPIPE SIGUSR1 nostop noprint pass
run
bt 14
info registers
x/6i $pc
