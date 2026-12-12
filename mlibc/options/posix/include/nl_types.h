#ifndef NL_TYPES_H
#define NL_TYPES_H

#define NL_SETD 1
#define NL_CAT_LOCALE 1

typedef void *nl_catd;
typedef int nl_item;

#ifdef __cplusplus
extern "C" {
#endif

#ifndef __MLIBC_ABI_ONLY

nl_catd catopen(const char *__name, int __flag);
char *catgets(nl_catd __catd, int __set, int __msg, const char *__s);
int catclose(nl_catd __catd);

#endif

#ifdef __cplusplus
}
#endif

#endif
