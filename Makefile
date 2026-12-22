TITLE_ID = PKTV00001
TARGET   = PocketVideo
OBJS     = src/main.o src/network.o src/invidious.o src/ui.o src/emoji_colr.o src/cJSON.o src/compat.o

LIBS = -lSDL2 -lfreetype -lbz2 -lpng -ljpeg -lz -lcurl -lssl -lcrypto -lzstd -lpthread \
       -lSceLibKernel_stub -lSceDisplay_stub -lSceGxm_stub -lSceCtrl_stub \
       -lSceTouch_stub -lSceHid_stub -lSceMotion_stub -lScePower_stub \
       -lScePgf_stub -lScePvf_stub -lSceCommonDialog_stub -lSceIme_stub \
       -lSceNet_stub -lSceNetCtl_stub -lSceAudio_stub -lSceAudioIn_stub \
       -lSceSysmodule_stub -lSceAppMgr_stub -lSceAppUtil_stub \
       -lSceProcessmgr_stub -lSceAvPlayer_stub -lm

PREFIX  = arm-vita-eabi
CC      = $(PREFIX)-gcc
CFLAGS  = -Wall -O2 -Iinclude -I$(VITASDK)/arm-vita-eabi/include -I$(VITASDK)/arm-vita-eabi/include/SDL2 -I$(VITASDK)/arm-vita-eabi/include/freetype2
LDFLAGS = -Wl,-q -Wl,--allow-multiple-definition -Wl,--defsym=__sce_headroom=0x10000 \
          -Wl,--wrap=socket -Wl,--wrap=_close_r -Wl,--wrap=setsockopt \
          -Wl,--wrap=_fcntl_r -Wl,--wrap=connect -Wl,--wrap=recv \
          -Wl,--wrap=_read_r -Wl,--wrap=send -Wl,--wrap=_write_r
ASFLAGS = $(CFLAGS)

all: $(TARGET).vpk

%.vpk: eboot.bin
	vita-mksfoex -s TITLE_ID=$(TITLE_ID) "PocketVideo" param.sfo
	vita-pack-vpk -s param.sfo -b eboot.bin \
		--add sce_sys/icon0.png=sce_sys/icon0.png \
		--add sce_sys/livearea/contents/bg.png=sce_sys/livearea/contents/bg.png \
		--add sce_sys/livearea/contents/startup.png=sce_sys/livearea/contents/startup.png \
		--add sce_sys/livearea/contents/template.xml=sce_sys/livearea/contents/template.xml \
		--add assets/fonts/NotoSans-Regular.ttf=assets/fonts/NotoSans-Regular.ttf \
		--add assets/fonts/NotoColorEmoji-Regular.ttf=assets/fonts/NotoColorEmoji-Regular.ttf \
		--add assets/fonts/NotoSansJP-Regular.ttf=assets/fonts/NotoSansJP-Regular.ttf \
		--add assets/textures/bg.png=assets/textures/bg.png \
		--add assets/textures/bubble_glass.png=assets/textures/bubble_glass.png \
		--add assets/sounds/bubble_pop.wav=assets/sounds/bubble_pop.wav \
		--add assets/sounds/peel.wav=assets/sounds/peel.wav \
		--add assets/openssl.cnf=assets/openssl.cnf \
		--add assets/cacert.pem=assets/cacert.pem \
		$@

eboot.bin: $(TARGET).velf
	vita-make-fself -c $< $@

%.velf: %.elf
	vita-elf-create $< $@

$(TARGET).elf: $(OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) $^ $(LIBS) -o $@

clean:
	@rm -rf $(TARGET).vpk $(TARGET).velf $(TARGET).elf $(OBJS) param.sfo eboot.bin
