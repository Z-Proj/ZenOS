#ifndef _LINUX_KD_H
#define _LINUX_KD_H

#define KDGETLED 0x4B31
#define KDSETLED 0x4B32
#define KDSETMODE 0x4B3A
#define KDGETMODE 0x4B3B
#define KD_TEXT 0x00
#define KD_GRAPHICS 0x01
#define KDGKBMODE 0x4B44
#define KDSKBMODE 0x4B45
#define K_RAW 0x00
#define K_XLATE 0x01
#define K_MEDIUMRAW 0x02
#define K_UNICODE 0x03
#define K_OFF 0x04
#define KDGKBENT 0x4B46
#define KDSKBENT 0x4B47
#define KDGKBLED 0x4B64
#define KDSKBLED 0x4B65
#define KDSKBMUTE 0x4B51

#endif
