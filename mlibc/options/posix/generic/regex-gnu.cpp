#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif
#include <regex.h>
#include <stdlib.h>
#include <string.h>

extern "C" {

reg_syntax_t re_syntax_options = 0;

reg_syntax_t re_set_syntax(reg_syntax_t syntax) {
	reg_syntax_t old = re_syntax_options;
	re_syntax_options = syntax;
	return old;
}

const char *re_compile_pattern(const char *pattern, size_t length, struct re_pattern_buffer *buffer) {
	static char msg[128];
	int flags = REG_NEWLINE;
	if (re_syntax_options & RE_NO_BK_PARENS)
		flags |= REG_EXTENDED;
	if (re_syntax_options & RE_ICASE)
		flags |= REG_ICASE;
	char *copy = (char *)malloc(length + 1);
	if (!copy)
		return "Memory exhausted";
	memcpy(copy, pattern, length);
	copy[length] = 0;
	int rc = regcomp(buffer, copy, flags);
	free(copy);
	buffer->not_bol = 0;
	buffer->not_eol = 0;
	if (rc) {
		regerror(rc, buffer, msg, sizeof(msg));
		return msg;
	}
	return NULL;
}

int re_compile_fastmap(struct re_pattern_buffer *) {
	return 0;
}

static int run(struct re_pattern_buffer *buf, const char *str, regoff_t length, regoff_t from, regmatch_t *m, size_t n) {
	int flags = 0;
	if ((buf->not_bol || from > 0) && !(from > 0 && str[from - 1] == '\n'))
		flags |= REG_NOTBOL;
	if (buf->not_eol)
		flags |= REG_NOTEOL;
	m[0].rm_so = from;
	m[0].rm_eo = length;
	return regexec(buf, str, n, m, flags | REG_STARTEND);
}

static void fill(struct re_registers *regs, const regmatch_t *m, size_t n) {
	if (!regs)
		return;
	if (!regs->start || regs->num_regs < n) {
		regs->start = (regoff_t *)realloc(regs->start, n * sizeof(regoff_t));
		regs->end = (regoff_t *)realloc(regs->end, n * sizeof(regoff_t));
		if (!regs->start || !regs->end)
			return;
	}
	regs->num_regs = n;
	for (size_t i = 0; i < n; i++) {
		regs->start[i] = m[i].rm_so;
		regs->end[i] = m[i].rm_eo;
	}
}

regoff_t re_search(struct re_pattern_buffer *buf, const char *str, regoff_t length,
		regoff_t start, regoff_t range, struct re_registers *regs) {
	if (start < 0 || start > length)
		return -1;
	size_t n = buf->re_nsub + 1;
	regmatch_t *m = (regmatch_t *)malloc(n * sizeof(regmatch_t));
	regmatch_t *best = (regmatch_t *)malloc(n * sizeof(regmatch_t));
	if (!m || !best) {
		free(m);
		free(best);
		return -2;
	}
	regoff_t result = -1;
	regoff_t last = start + range;
	if (last < 0)
		last = 0;
	if (last > length)
		last = length;
	if (range >= 0) {
		int rc = run(buf, str, length, start, m, n);
		if (rc == REG_OK && m[0].rm_so <= last) {
			result = m[0].rm_so;
			memcpy(best, m, n * sizeof(regmatch_t));
		} else if (rc != REG_OK && rc != REG_NOMATCH) {
			result = -2;
		}
	} else {
		regoff_t pos = last;
		while (pos <= start) {
			int rc = run(buf, str, length, pos, m, n);
			if (rc == REG_NOMATCH)
				break;
			if (rc != REG_OK) {
				result = -2;
				break;
			}
			if (m[0].rm_so > start)
				break;
			result = m[0].rm_so;
			memcpy(best, m, n * sizeof(regmatch_t));
			pos = m[0].rm_so + 1;
		}
	}
	if (result >= 0)
		fill(regs, best, n);
	free(m);
	free(best);
	return result;
}

regoff_t re_match(struct re_pattern_buffer *buf, const char *str, regoff_t length,
		regoff_t start, struct re_registers *regs) {
	if (start < 0 || start > length)
		return -1;
	size_t n = buf->re_nsub + 1;
	regmatch_t *m = (regmatch_t *)malloc(n * sizeof(regmatch_t));
	if (!m)
		return -2;
	regoff_t result = -1;
	int rc = run(buf, str, length, start, m, n);
	if (rc == REG_OK && m[0].rm_so == start) {
		result = m[0].rm_eo - m[0].rm_so;
		fill(regs, m, n);
	} else if (rc != REG_OK && rc != REG_NOMATCH) {
		result = -2;
	}
	free(m);
	return result;
}

}
