#ifndef _ARPA_TELNET_H
#define _ARPA_TELNET_H

#ifdef __cplusplus
extern "C" {
#endif

#define	IAC 255
#define	DONT 254
#define	DO 253
#define	WONT 252
#define	WILL 251
#define	SB 250
#define	GA 249
#define	EL 248
#define	EC 247
#define	AYT 246
#define	AO 245
#define	IP 244
#define	BREAK 243
#define	DM 242
#define	NOP 241
#define	SE 240
#define	EOR 239
#define	ABORT 238
#define	SUSP 237
#define	xEOF 236

#define SYNCH 242

#define TELCMD_FIRST xEOF
#define TELCMD_LAST IAC
#define TELCMD_OK(x) ((unsigned int)(x) <= TELCMD_LAST && (unsigned int)(x) >= TELCMD_FIRST)
#define TELCMD(x) telcmds[(x)-TELCMD_FIRST]

#ifdef TELCMDS
const char *telcmds[] = {
	"xEOF", "SUSP", "ABORT", "EOR", "SE", "NOP", "DM", "BREAK", "IP", "AO", "AYT", "EC", "EL", "GA", "SB", "WILL", "WONT", "DO", "DONT", "IAC", 0,
};
#else
extern const char *telcmds[];
#endif

#define	TELOPT_BINARY 0
#define	TELOPT_ECHO 1
#define	TELOPT_RCP 2
#define	TELOPT_SGA 3
#define	TELOPT_NAMS 4
#define	TELOPT_STATUS 5
#define	TELOPT_TM 6
#define	TELOPT_RCTE 7
#define	TELOPT_NAOL 8
#define	TELOPT_NAOP 9
#define	TELOPT_NAOCRD 10
#define	TELOPT_NAOHTS 11
#define	TELOPT_NAOHTD 12
#define	TELOPT_NAOFFD 13
#define	TELOPT_NAOVTS 14
#define	TELOPT_NAOVTD 15
#define	TELOPT_NAOLFD 16
#define	TELOPT_XASCII 17
#define	TELOPT_LOGOUT 18
#define	TELOPT_BM 19
#define	TELOPT_DET 20
#define	TELOPT_SUPDUP 21
#define	TELOPT_SUPDUPOUTPUT 22
#define	TELOPT_SNDLOC 23
#define	TELOPT_TTYPE 24
#define	TELOPT_EOR 25
#define	TELOPT_TUID 26
#define	TELOPT_OUTMRK 27
#define	TELOPT_TTYLOC 28
#define	TELOPT_3270REGIME 29
#define	TELOPT_X3PAD 30
#define	TELOPT_NAWS 31
#define	TELOPT_TSPEED 32
#define	TELOPT_LFLOW 33
#define	TELOPT_LINEMODE 34
#define	TELOPT_XDISPLOC 35
#define	TELOPT_OLD_ENVIRON 36
#define	TELOPT_AUTHENTICATION 37
#define	TELOPT_ENCRYPT 38
#define	TELOPT_NEW_ENVIRON 39
#define	TELOPT_EXOPL 255

#define TELOPT_FIRST TELOPT_BINARY
#define TELOPT_LAST TELOPT_NEW_ENVIRON
#define TELOPT_OK(x) ((unsigned int)(x) <= TELOPT_LAST)
#define TELOPT(x) telopts[(x)-TELOPT_FIRST]

#ifdef TELOPTS
const char *telopts[TELOPT_LAST + 1] = {
	"BINARY", "ECHO", "RCP", "SGA", "NAMS", "STATUS", "TM", "RCTE", "NAOL", "NAOP", "NAOCRD", "NAOHTS", "NAOHTD", "NAOFFD", "NAOVTS", "NAOVTD", "NAOLFD", "XASCII", "LOGOUT", "BM", "DET", "SUPDUP", "SUPDUPOUTPUT", "SNDLOC", "TTYPE", "EOR", "TUID", "OUTMRK", "TTYLOC", "3270REGIME", "X3PAD", "NAWS", "TSPEED", "LFLOW", "LINEMODE", "XDISPLOC", "OLD_ENVIRON", "AUTHENTICATION", "ENCRYPT", "NEW_ENVIRON",
	0
};
#else
extern const char *telopts[];
#endif

#define NTELOPTS (1 + TELOPT_LAST)

#define TELQUAL_IS 0
#define TELQUAL_SEND 1
#define TELQUAL_INFO 2
#define TELQUAL_REPLY 2
#define TELQUAL_NAME 3

#define LFLOW_OFF 0
#define LFLOW_ON 1
#define LFLOW_RESTART_ANY 2
#define LFLOW_RESTART_XON 3

#define LM_MODE 1
#define LM_FORWARDMASK 2
#define LM_SLC 3

#define MODE_EDIT 0x01
#define MODE_TRAPSIG 0x02
#define MODE_ACK 0x04
#define MODE_SOFT_TAB 0x08
#define MODE_LIT_ECHO 0x10
#define MODE_MASK 0x1f
#define MODE_FLOW 0x0100
#define MODE_ECHO 0x0200
#define MODE_INBIN 0x0400
#define MODE_OUTBIN 0x0800
#define MODE_FORCE 0x1000

#define ENV_VAR 0
#define ENV_VALUE 1
#define ENV_ESC 2
#define ENV_USERVAR 3

#define NEW_ENV_VAR 0
#define NEW_ENV_VALUE 1
#define NEW_ENV_ESC 2
#define NEW_ENV_USERVAR 3

#define TELQUAL_REMOTE 0
#define XDISPLOC_IS 0

#ifdef __cplusplus
}
#endif

#endif
