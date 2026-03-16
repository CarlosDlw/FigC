# Makefile for FigC src/

CC= gcc -std=gnu99
CFLAGS= -O2 -Wall -Wextra $(MYCFLAGS)
LDFLAGS= $(MYLDFLAGS)
LIBS= -lm -lffi -ldl -lsqlite3 $(MYLIBS)
RM= rm -f

MYCFLAGS=
MYLDFLAGS=
MYLIBS=

# --- Targets ---

FIG_T= fig

CORE_O= fmem.o fintern.o farena.o fpool.o fobject.o fstring.o flex.o fparser.o fstate.o fctype.o fcheck.o fvm.o ffunc.o fbaselib.o ferror.o fmodule.o fcorolib.o fdo.o ftoml.o fregistry.o fmodlib_test.o fmodlib_arrays.o fmodlib_crypto.o fmodlib_csv.o fmodlib_date.o fmodlib_debug.o fmodlib_http.o fmodlib_io.o fmodlib_json.o fmodlib_math.o fmodlib_objects.o fmodlib_path.o fmodlib_regex.o fmodlib_runtime.o fmodlib_strings.o fmodlib_system.o fmodlib_term.o fmodlib_ffi.o fmodlib_sqlite.o fmodlib_socket.o flsp.o fchunk.o fcompiler.o fbvm.o

FIG_O= fig.o

ALL_O= $(CORE_O) $(FIG_O)

# --- Rules ---

default: $(FIG_T)

all: $(FIG_T)

$(FIG_T): $(ALL_O)
	$(CC) -o $@ $(LDFLAGS) $(ALL_O) $(LIBS)

clean:
	$(RM) $(FIG_T) $(ALL_O)

# --- Compile rules ---

.c.o:
	$(CC) $(CFLAGS) -c $<

# --- Dependencies ---

fmem.o: fmem.c fmem.h fprefix.h
fintern.o: fintern.c fintern.h fmem.h fprefix.h
farena.o: farena.c farena.h fprefix.h
fpool.o: fpool.c fpool.h fobject.h fmem.h fprefix.h
fobject.o: fobject.c fobject.h fmem.h fintern.h fpool.h fstate.h fcorolib.h fprefix.h flimits.h
fstring.o: fstring.c fstring.h fmem.h fprefix.h
flex.o: flex.c flex.h fmem.h fprefix.h
fparser.o: fparser.c fparser.h flex.h fmem.h fstring.h fprefix.h flimits.h
fstate.o: fstate.c fstate.h fobject.h fmem.h fprefix.h figconf.h
fctype.o: fctype.c fctype.h
fcheck.o: fcheck.c fcheck.h fctype.h fparser.h ferror.h fmem.h fprefix.h
fvm.o: fvm.c fvm.h ffunc.h fbaselib.h fparser.h fstate.h fobject.h fmem.h fstring.h fprefix.h fdo.h fcorolib.h farena.h
ffunc.o: ffunc.c ffunc.h fvm.h fobject.h fparser.h fstate.h fmem.h fstring.h fprefix.h
fbaselib.o: fbaselib.c fbaselib.h fvm.h fobject.h fparser.h fstate.h fmem.h fprefix.h
ferror.o: ferror.c ferror.h fstate.h fobject.h fprefix.h
fmodule.o: fmodule.c fmodule.h fobject.h fstate.h fmodlib_test.h fmodlib_arrays.h fmodlib_crypto.h fmodlib_csv.h fmodlib_date.h fmodlib_debug.h fmodlib_http.h fmodlib_io.h fmodlib_json.h fmodlib_math.h fmodlib_objects.h fmodlib_path.h fmodlib_regex.h fmodlib_runtime.h fmodlib_strings.h fmodlib_system.h fmodlib_term.h fmodlib_ffi.h fmodlib_sqlite.h fmodlib_socket.h
fmodlib_debug.o: fmodlib_debug.c fmodlib_debug.h fmem.h ferror.h fobject.h fstate.h
fmodlib_arrays.o: fmodlib_arrays.c fmodlib_arrays.h fvm.h fmem.h ferror.h fstring.h fobject.h fstate.h
fmodlib_date.o: fmodlib_date.c fmodlib_date.h fmem.h ferror.h fobject.h fstate.h
fmodlib_crypto.o: fmodlib_crypto.c fmodlib_crypto.h fmem.h ferror.h fobject.h fstate.h
fmodlib_csv.o: fmodlib_csv.c fmodlib_csv.h fmem.h ferror.h fobject.h fstate.h
fmodlib_http.o: fmodlib_http.c fmodlib_http.h fmem.h ferror.h fobject.h fstate.h
fmodlib_io.o: fmodlib_io.c fmodlib_io.h fmem.h ferror.h fobject.h fstate.h
fmodlib_json.o: fmodlib_json.c fmodlib_json.h fmem.h ferror.h fobject.h fstate.h
fmodlib_math.o: fmodlib_math.c fmodlib_math.h fmem.h ferror.h fobject.h fstate.h
fmodlib_objects.o: fmodlib_objects.c fmodlib_objects.h fvm.h fmem.h ferror.h fobject.h fstate.h
fmodlib_path.o: fmodlib_path.c fmodlib_path.h fmem.h ferror.h fobject.h fstate.h
fmodlib_regex.o: fmodlib_regex.c fmodlib_regex.h fmem.h ferror.h fobject.h fstate.h
fmodlib_runtime.o: fmodlib_runtime.c fmodlib_runtime.h fmem.h ferror.h fobject.h fstate.h figconf.h
fmodlib_strings.o: fmodlib_strings.c fmodlib_strings.h fmem.h ferror.h fobject.h fstate.h
fmodlib_system.o: fmodlib_system.c fmodlib_system.h fmem.h ferror.h fobject.h fstate.h
fmodlib_term.o: fmodlib_term.c fmodlib_term.h fvm.h fmem.h ferror.h fobject.h fstate.h
fmodlib_ffi.o: fmodlib_ffi.c fmodlib_ffi.h fvm.h ffunc.h fmem.h ferror.h fobject.h fstate.h
fmodlib_sqlite.o: fmodlib_sqlite.c fmodlib_sqlite.h fmem.h ferror.h fobject.h fstate.h
fmodlib_socket.o: fmodlib_socket.c fmodlib_socket.h fmem.h ferror.h fobject.h fstate.h
fmodlib_test.o: fmodlib_test.c fmodlib_test.h fvm.h ffunc.h fmem.h ferror.h fobject.h fstate.h
fcorolib.o: fcorolib.c fcorolib.h fprefix.h figconf.h fmem.h
fdo.o: fdo.c fdo.h fcorolib.h fobject.h fstate.h fvm.h fmem.h fprefix.h figconf.h
fig.o: fig.c fprefix.h figconf.h fparser.h fcheck.h fvm.h fstate.h fmem.h fmodlib_test.h flsp.h fintern.h farena.h fpool.h fchunk.h fcompiler.h fbvm.h
flsp.o: flsp.c flsp.h fparser.h fcheck.h fctype.h ferror.h fmem.h
fchunk.o: fchunk.c fchunk.h fopcode.h fobject.h fmem.h fprefix.h
fcompiler.o: fcompiler.c fcompiler.h fopcode.h fchunk.h fobject.h fparser.h flex.h fprefix.h
fbvm.o: fbvm.c fbvm.h fopcode.h fchunk.h fobject.h fstate.h ferror.h fmem.h fprefix.h

.PHONY: all clean default
