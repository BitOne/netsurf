# SpiderMonkey, the script engine of Firefox

$(OBJROOT)/spidermonkey/prelude.js.inc: $(wildcard content/handlers/javascript/spidermonkey/prelude/*.js) $(TOOLROOT)/xxd
	$(Q)$(MKDIR) -p $(OBJROOT)/spidermonkey
	$(VQ)echo "     XXD: prelude.js"
	$(Q)cat $(sort $(filter %.js,$^)) > $(OBJROOT)/spidermonkey/prelude.js
	$(Q)cd $(OBJROOT)/spidermonkey && $(CURDIR)/$(TOOLROOT)/xxd -i prelude.js > prelude.js.inc

content/handlers/javascript/spidermonkey/engine.cpp: $(OBJROOT)/spidermonkey/prelude.js.inc

S_JAVASCRIPT += content.c spidermonkey/host.c spidermonkey/selectors.cpp spidermonkey/canvas.cpp spidermonkey/media.cpp spidermonkey/crypto.cpp spidermonkey/script_cache.cpp spidermonkey/engine.cpp

CXXFLAGS += -g -O2 -std=gnu++20 -fno-rtti -fno-exceptions -Wno-invalid-offsetof \
	$(shell pkg-config --cflags mozjs-140) -I$(OBJROOT)/spidermonkey
LDFLAGS += $(shell pkg-config --libs mozjs-140) -lstdc++ $(MEDIA_LIBS)
