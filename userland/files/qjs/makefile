APP = qjs
SRCS = quickjs.c quickjs-libc.c libregexp.c libunicode.c dtoa.c qjs.c gen/repl.c gen/standalone.c
USER_OPT = -O2 -flto=auto
CFLAGS = -w -D_GNU_SOURCE -DQUICKJS_NG_BUILD -DJS_NO_MALLOC_USABLE_SIZE -DJS_NO_EXEPATH

include ../../mlibc_app.mk
