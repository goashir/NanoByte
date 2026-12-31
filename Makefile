CXX := g++.exe
DEPS := build/deps/install
CXXFLAGS := -std=c++20 -O2 -Wall -Wextra -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DNTDDI_VERSION=0x0A000003
CXXFLAGS += -isystem build/deps/quic -DCURL_STATICLIB -DLEXBOR_STATIC -isystem $(DEPS)/include
LDLIBS := -luserenv -ladvapi32 -lcrypt32 -lwinhttp -lpsapi -lshell32 -lole32 -luuid -lcomdlg32 -ldwmapi -lgdiplus -lgdi32 -lcomctl32
LDLIBS += -lnormaliz -lbcrypt -lsecur32 -lws2_32 -liphlpapi -lshlwapi
LDLIBS += -ldwrite -ld2d1 -ld3d11 -ldxgi -lwindowscodecs
LDFLAGS := -static -s -municode
ifeq ($(MODE),test)
    CXXFLAGS += -DBROWSER_SMOKE_TEST
    OUTPUT := build/test.exe
else
    LDFLAGS += -mwindows
    OUTPUT := build/NanoByte.exe
endif

SOURCES := main.cpp $(wildcard src/*.cpp src/ui/*.cpp src/storage/*.cpp src/engine/*.cpp)
ifeq ($(MODE),test)
    QJS := build/deps/quickjs-0.18.0
    QJS_OBJECTS := $(addprefix build/test/,quickjs.o dtoa.o libregexp.o libunicode.o)
    SOURCES += tests/document.cpp
endif
OBJECTS := $(patsubst %.cpp,build/$(MODE)/%.o,$(SOURCES))
$(OUTPUT): $(QJS_OBJECTS) $(OBJECTS) build/resource.o build/libsqlite.a $(DEPS)/lib/libcurl.a $(DEPS)/lib/libzs.a $(DEPS)/lib/libnghttp2.a $(DEPS)/lib/libbrotlidec.a $(DEPS)/lib/libbrotlicommon.a $(DEPS)/lib/libzstd.a \
    $(DEPS)/lib/libngtcp2_crypto_ossl.a $(DEPS)/lib/libngtcp2.a $(DEPS)/lib/libnghttp3.a \
    build/deps/openssl-3.5.10/libssl.a build/deps/openssl-3.5.10/libcrypto.a $(DEPS)/lib/liblexbor_static.a
	$(CXX) $^ -o $@ $(LDFLAGS) $(LDLIBS)

LEXBOR_SOURCES := document dom_snapshot responsive_images style css_rules
$(addprefix build/$(MODE)/src/engine/,$(addsuffix .o,$(LEXBOR_SOURCES))): $(DEPS)/lib/liblexbor_static.a

build/$(MODE)/%.o: %.cpp Makefile
	$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@

build/resource.o: Browser.rc Browser.manifest sites.sql THIRD_PARTY.txt
	windres.exe Browser.rc -O coff -o $@

build/libsqlite.a: sqlite.def
	dlltool.exe -d sqlite.def -l $@

-include $(OBJECTS:.o=.d)


ifeq ($(MODE),test)
build/test/src/engine/script.o: CXXFLAGS += -isystem $(QJS)
$(QJS_OBJECTS): build/test/%.o: $(QJS)/%.c Makefile
	gcc.exe -std=gnu11 -O2 -D_GNU_SOURCE -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=0x0A00 -MMD -MP -c $< -o $@
-include $(QJS_OBJECTS:.o=.d)
endif
