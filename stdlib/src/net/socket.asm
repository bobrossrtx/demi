; net.asm — stdlib.net.socket: TCP/UDP sockets via socketcall (vector 102).
; Linux socketcall sub-calls: socket=1, bind=2, connect=3, listen=4,
; accept=5, send=9, recv=10. VM-space pointers translate with r15.
; The args array lives on our own stack (native addresses).

; net_socketcall: issue SYS_socketcall(102) — rdi = subcall,
; rsi = pointer to the args array. Returns the kernel result in RAX.
.function net_socketcall
net_socketcall:
    MOV RAX, 102
    SYSCALL
    RET

; net.socket.socket(domain, type, protocol) -> fd
.global net_socket_socket
.function net_socket_socket
net_socket_socket:
    MOV [RBP-8], RDI
    MOV [RBP-16], RSI
    MOV [RBP-24], RDX
    MOV RDI, 1              ; socketcall: socket
    LEA RSI, [RBP-24]
    CALL net_socketcall
    RET

; net.socket.bind(fd, addr_vm, len) -> 0/-1
.global net_socket_bind
.function net_socket_bind
net_socket_bind:
    ADD RSI, R15            ; sockaddr host pointer
    MOV [RBP-8], RDI
    MOV [RBP-16], RSI
    MOV [RBP-24], RDX
    MOV RDI, 2              ; socketcall: bind
    LEA RSI, [RBP-24]
    CALL net_socketcall
    RET

; net.socket.listen(fd, backlog) -> 0/-1
.global net_socket_listen
.function net_socket_listen
net_socket_listen:
    MOV [RBP-8], RDI
    MOV [RBP-16], RSI
    MOV RDI, 4              ; socketcall: listen
    LEA RSI, [RBP-16]
    CALL net_socketcall
    RET

; net.socket.accept(fd, addr_vm, len_vm) -> new fd
.global net_socket_accept
.function net_socket_accept
net_socket_accept:
    ADD RSI, R15            ; sockaddr host pointer
    ADD RDX, R15            ; addrlen host pointer
    MOV [RBP-8], RDI
    MOV [RBP-16], RSI
    MOV [RBP-24], RDX
    MOV RDI, 5              ; socketcall: accept
    LEA RSI, [RBP-16]
    CALL net_socketcall
    RET

; net.socket.connect(fd, addr_vm, len) -> 0/-1
.global net_socket_connect
.function net_socket_connect
net_socket_connect:
    ADD RSI, R15
    MOV [RBP-8], RDI
    MOV [RBP-16], RSI
    MOV [RBP-24], RDX
    MOV RDI, 3              ; socketcall: connect
    LEA RSI, [RBP-16]
    CALL net_socketcall
    RET

; net.socket.send(fd, buf_vm, n) -> byte count
.global net_socket_send
.function net_socket_send
net_socket_send:
    ADD RSI, R15
    MOV [RBP-8], RDI
    MOV [RBP-16], RSI
    MOV [RBP-24], RDX
    XOR RCX, RCX
    MOV [RBP-32], RCX       ; flags = 0
    MOV RDI, 9              ; socketcall: send
    LEA RSI, [RBP-32]
    CALL net_socketcall
    RET

; net.socket.recv(fd, buf_vm, n) -> byte count
.global net_socket_recv
.function net_socket_recv
net_socket_recv:
    ADD RSI, R15
    MOV [RBP-8], RDI
    MOV [RBP-16], RSI
    MOV [RBP-24], RDX
    XOR RCX, RCX
    MOV [RBP-32], RCX
    MOV RDI, 10             ; socketcall: recv
    LEA RSI, [RBP-32]
    CALL net_socketcall
    RET

; net.socket.close(fd) -> 0/-1
.global net_socket_close
.function net_socket_close
net_socket_close:
    MOV RAX, 3              ; SYS_close
    SYSCALL
    RET
