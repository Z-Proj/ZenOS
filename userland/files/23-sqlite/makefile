NAME := sqlite
include ../../toolchain/deplib.mk

SQL := $(FILES)/sqlite3
LIB := $(USR)/lib/libsqlite3.a
DEFS := -DSQLITE_THREADSAFE=1 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_OMIT_WAL -DSQLITE_OMIT_SHARED_CACHE \
	-DSQLITE_MAX_MMAP_SIZE=0 -DSQLITE_TEMP_STORE=3 -DSQLITE_ENABLE_FTS5 -DSQLITE_ENABLE_RTREE \
	-DSQLITE_ENABLE_MATH_FUNCTIONS -DSQLITE_EXTRA_INIT=zen_sqlite_init

all: $(LIB)

$(LIB): $(SQL)/sqlite3.c $(SQL)/zeninit.c makefile
	mkdir -p $(WORK) $(USR)/lib/pkgconfig $(USR)/include
	$(TC)/zenos-cc -O2 -fPIC -w $(DEFS) -c $(SQL)/sqlite3.c -o $(WORK)/sqlite3.o
	$(TC)/zenos-cc -O2 -fPIC -w $(DEFS) -I$(SQL) -c $(SQL)/zeninit.c -o $(WORK)/zeninit.o
	llvm-ar rcs $@ $(WORK)/sqlite3.o $(WORK)/zeninit.o
	cp $(SQL)/sqlite3.h $(SQL)/sqlite3ext.h $(USR)/include/
	v=$$(sed -n 's/^#define SQLITE_VERSION  *"\(.*\)"/\1/p' $(SQL)/sqlite3.h); \
	printf 'prefix=$(USR)\nlibdir=$${prefix}/lib\nincludedir=$${prefix}/include\n\nName: SQLite\nDescription: SQLite\nVersion: %s\nLibs: -L$${libdir} -lsqlite3 -lm\nCflags: -I$${includedir}\n' $$v > $(USR)/lib/pkgconfig/sqlite3.pc
