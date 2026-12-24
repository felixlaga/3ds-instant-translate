CXX := clang++
CXXFLAGS := -std=gnu++17 -Wall -Wextra -Werror -O2 -DTRANSLATE_NO_TLS -I../plugin/Includes

SRCS := \
	test_plugin_core.cpp \
	../plugin/Sources/config.cpp \
	../plugin/Sources/framebuffer.cpp \
	../plugin/Sources/jpeg_encoder.cpp \
	../plugin/Sources/base64.cpp \
	../plugin/Sources/protocol.cpp \
	../plugin/Sources/text_wrap.cpp \
	../plugin/Sources/overlay.cpp \
	../plugin/Sources/hotkeys.cpp \
	../plugin/Sources/http_client.cpp

test_plugin_core: $(SRCS)
	$(CXX) $(CXXFLAGS) $(SRCS) -o $@

run: test_plugin_core
	./test_plugin_core

clean:
	rm -f test_plugin_core test_3ds_frame.jpg

.PHONY: run clean
