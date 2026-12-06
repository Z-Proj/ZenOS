#ifndef _REGEX_H
#define _REGEX_H

#ifdef __cplusplus
extern "C" {
#endif

#define __need_ptrdiff_t
#include <stddef.h>
#undef __need_ptrdiff_t

#include <bits/size_t.h>

typedef ptrdiff_t regoff_t;

typedef struct re_pattern_buffer {
	size_t re_nsub;
	void *__opaque, *__padding[4];
	size_t __nsub2;
	char __padding2;
	int not_bol;
	int not_eol;
} regex_t;

typedef struct {
	regoff_t rm_so;
	regoff_t rm_eo;
} regmatch_t;

/* Flags for regcomp(). */
#define REG_EXTENDED 1
#define REG_ICASE 2
#define REG_NEWLINE 4
#define REG_NOSUB 8

/* Flags for regexec(). */
#define REG_NOTBOL 1
#define REG_NOTEOL 2
#define REG_STARTEND 4

/* Errors for regcomp() and regexec(). */
#define REG_OK 0
#define REG_NOMATCH 1
#define REG_BADPAT 2
#define REG_ECOLLATE 3
#define REG_ECTYPE 4
#define REG_EESCAPE 5
#define REG_ESUBREG 6
#define REG_EBRACK 7
#define REG_EPAREN 8
#define REG_EBRACE 9
#define REG_BADBR 10
#define REG_ERANGE 11
#define REG_ESPACE 12
#define REG_BADRPT 13

/* Obsolete in POSIX. */
#define REG_ENOSYS -1

#ifndef __MLIBC_ABI_ONLY

int regcomp(regex_t *__restrict __regex, const char *__restrict __pattern, int __flags);
int regexec(const regex_t *__restrict __regex, const char *__restrict __string, size_t __nmatch,
		regmatch_t *__restrict __pmatch, int __flags);
size_t regerror(int __errcode, const regex_t *__restrict __regex, char *__restrict __errbuf, size_t __errbuf_size);
void regfree(regex_t *__regex);

#endif /* !__MLIBC_ABI_ONLY */


#if defined(_GNU_SOURCE) || defined(_DEFAULT_SOURCE)

typedef unsigned long reg_syntax_t;

#define RE_BACKSLASH_ESCAPE_IN_LISTS 1UL
#define RE_BK_PLUS_QM 2UL
#define RE_CHAR_CLASSES 4UL
#define RE_CONTEXT_INDEP_ANCHORS 8UL
#define RE_CONTEXT_INDEP_OPS 16UL
#define RE_CONTEXT_INVALID_OPS 32UL
#define RE_DOT_NEWLINE 64UL
#define RE_DOT_NOT_NULL 128UL
#define RE_HAT_LISTS_NOT_NEWLINE 256UL
#define RE_INTERVALS 512UL
#define RE_LIMITED_OPS 1024UL
#define RE_NEWLINE_ALT 2048UL
#define RE_NO_BK_BRACES 4096UL
#define RE_NO_BK_PARENS 8192UL
#define RE_NO_BK_REFS 16384UL
#define RE_NO_BK_VBAR 32768UL
#define RE_NO_EMPTY_RANGES 65536UL
#define RE_UNMATCHED_RIGHT_PAREN_ORD 131072UL
#define RE_NO_POSIX_BACKTRACKING 262144UL
#define RE_NO_GNU_OPS 524288UL
#define RE_DEBUG 1048576UL
#define RE_INVALID_INTERVAL_ORD 2097152UL
#define RE_ICASE 4194304UL
#define RE_CARET_ANCHORS_HERE 8388608UL
#define RE_CONTEXT_INVALID_DUP 16777216UL
#define RE_NO_SUB 33554432UL

#define RE_SYNTAX_EMACS 0UL
#define _RE_SYNTAX_POSIX_COMMON (RE_CHAR_CLASSES | RE_DOT_NEWLINE | RE_DOT_NOT_NULL | RE_INTERVALS | RE_NO_EMPTY_RANGES)
#define RE_SYNTAX_POSIX_BASIC (_RE_SYNTAX_POSIX_COMMON | RE_BK_PLUS_QM | RE_CONTEXT_INVALID_DUP)
#define RE_SYNTAX_POSIX_MINIMAL_BASIC (_RE_SYNTAX_POSIX_COMMON | RE_LIMITED_OPS)
#define RE_SYNTAX_POSIX_EXTENDED (_RE_SYNTAX_POSIX_COMMON | RE_CONTEXT_INDEP_ANCHORS | RE_CONTEXT_INDEP_OPS | RE_NO_BK_BRACES | RE_NO_BK_PARENS | RE_NO_BK_VBAR | RE_CONTEXT_INVALID_OPS | RE_UNMATCHED_RIGHT_PAREN_ORD)
#define RE_SYNTAX_POSIX_MINIMAL_EXTENDED (_RE_SYNTAX_POSIX_COMMON | RE_CONTEXT_INDEP_ANCHORS | RE_CONTEXT_INVALID_OPS | RE_NO_BK_BRACES | RE_NO_BK_PARENS | RE_NO_BK_REFS | RE_NO_BK_VBAR | RE_UNMATCHED_RIGHT_PAREN_ORD)
#define RE_SYNTAX_GREP ((RE_SYNTAX_POSIX_BASIC | RE_NEWLINE_ALT) & ~(RE_CONTEXT_INVALID_DUP | RE_DOT_NOT_NULL))
#define RE_SYNTAX_EGREP ((RE_SYNTAX_POSIX_EXTENDED | RE_INVALID_INTERVAL_ORD | RE_NEWLINE_ALT) & ~(RE_CONTEXT_INVALID_OPS | RE_DOT_NOT_NULL))
#define RE_SYNTAX_POSIX_EGREP RE_SYNTAX_EGREP

struct re_registers {
	unsigned int num_regs;
	regoff_t *start;
	regoff_t *end;
};

#ifndef __MLIBC_ABI_ONLY

extern reg_syntax_t re_syntax_options;

reg_syntax_t re_set_syntax(reg_syntax_t __syntax);
const char *re_compile_pattern(const char *__pattern, size_t __length, struct re_pattern_buffer *__buffer);
int re_compile_fastmap(struct re_pattern_buffer *__buffer);
regoff_t re_search(struct re_pattern_buffer *__buffer, const char *__string, regoff_t __length,
		regoff_t __start, regoff_t __range, struct re_registers *__regs);
regoff_t re_match(struct re_pattern_buffer *__buffer, const char *__string, regoff_t __length,
		regoff_t __start, struct re_registers *__regs);

#endif

#endif

#ifdef __cplusplus
}
#endif

#endif
