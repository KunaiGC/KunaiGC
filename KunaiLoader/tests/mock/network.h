#pragma once
#include <gccore.h>
#include <arpa/inet.h>
#include <sys/select.h>
#include <sys/socket.h>
u32 net_gethostip(void);
s32 if_config(char *, char *, char *, bool);
s32 net_socket(u32 domain, u32 type, u32 protocol);
s32 net_sendto(s32 fd, const void *data, size_t size, u32 flags, struct sockaddr *to,
               socklen_t length);
s32 net_recvfrom(s32 fd, void *data, size_t size, u32 flags, struct sockaddr *from,
                 socklen_t *length);
s32 net_select(s32 count, fd_set *readers, fd_set *writers, fd_set *errors,
               struct timeval *timeout);
