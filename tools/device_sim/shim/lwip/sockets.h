#pragma once
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
static inline int lwip_accept(int fd, sockaddr* a, socklen_t* n) { return ::accept(fd, a, n); }
static inline int lwip_connect(int fd, const sockaddr* a, socklen_t n) { return ::connect(fd, a, n); }
static inline int lwip_ioctl(int fd, unsigned long r, int* v) { return ::ioctl(fd, r, v); }
static inline int lwip_close(int fd) { return ::close(fd); }
#define __const const
