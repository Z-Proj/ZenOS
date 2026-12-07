
APP = nqm

NQM_DIR ?= $(abspath ./NqM)
TARGET = x86_64-unknown-linux-gnu
FEATURES = zenos-threads

SYSROOT = $(abspath ../../sysroot)
LIBDIR = $(SYSROOT)/usr/lib
TARGET_DIR = $(NQM_DIR)/target/$(TARGET)/release

HF_REPO = Qwen/Qwen2.5-1.5B-Instruct
HF_REVISION = 989aa7980e4cf806f80c7fef2b1adb7bc71aa306

MODEL_DIR = models
HF_MODEL_DIR = $(MODEL_DIR)/qwen2.5-1.5b
MODEL_NQM = $(MODEL_DIR)/qwen.nqm

HF_FILES = \
	config.json \
	generation_config.json \
	merges.txt \
	model.safetensors \
	tokenizer.json \
	tokenizer_config.json \
	vocab.json \
	LICENSE

HF_BASE_URL = https://huggingface.co/$(HF_REPO)/resolve/$(HF_REVISION)

CURL ?= curl
PYTHON ?= python3

RUSTFLAGS = --cfg=zenos --check-cfg=cfg(zenos) \
	    -C no-redzone=yes \
	    -C linker=ld.lld \
	    -C linker-flavor=ld.lld \
            -C relocation-model=pic \
            -C link-arg=-m \
            -C link-arg=elf_x86_64 \
            -C link-arg=-pie \
            -C link-arg=-e \
            -C link-arg=_start \
            -C link-arg=-z \
            -C link-arg=max-page-size=0x1000 \
            -C link-arg=--dynamic-linker=/usr/lib/ld.so \
            -C link-arg=-rpath \
            -C link-arg=/usr/lib \
            -C link-arg=--sysroot=$(SYSROOT) \
            -C link-arg=-L$(LIBDIR) \
            -C link-arg=$(LIBDIR)/crti.o \
            -C link-arg=$(LIBDIR)/crt0.o \
            -C link-arg=-l:libc.so \
            -C link-arg=-l:libm.so \
            -C link-arg=$(LIBDIR)/crtn.o \
            -C link-arg=-z \
            -C link-arg=now \
            -C link-arg=-z \
            -C link-arg=relro

all:
	cd $(NQM_DIR) && RUSTFLAGS="$(RUSTFLAGS)" cargo build --release --target $(TARGET) --features $(FEATURES) --bin nqm-run
	cp $(TARGET_DIR)/nqm-run $(APP).elf

install: all
	../../../fat_man ../../../ZenOS.vhd delete /bin/$(APP) || true
	../../../fat_man ../../../ZenOS.vhd import $(APP).elf /bin/$(APP)

all: nqm-build model

nqm-build:
	cd $(NQM_DIR) && RUSTFLAGS="$(RUSTFLAGS)" cargo build --release --target $(TARGET) --features $(FEATURES) --bin nqm-run
	cp $(TARGET_DIR)/nqm-run $(APP).elf

install: all model
	../../../fat_man ../../../ZenOS.vhd delete /bin/$(APP) || true
	../../../fat_man ../../../ZenOS.vhd import $(APP).elf /bin/$(APP)
	../../../fat_man ../../../Storage.vhd mkdir /models || true
	../../../fat_man ../../../Storage.vhd delete /models/qwen.nqm || true
	../../../fat_man ../../../Storage.vhd import $(MODEL_NQM) /models/qwen.nqm

model-download: $(addprefix $(HF_MODEL_DIR)/,$(HF_FILES))

$(HF_MODEL_DIR)/%:
	@mkdir -p $(@D)
	$(CURL) -fL --retry 5 --retry-all-errors -C - \
		"$(HF_BASE_URL)/$*" \
		-o "$@.part"
	mv "$@.part" "$@"

model-convert: $(MODEL_NQM)

$(MODEL_NQM): $(addprefix $(HF_MODEL_DIR)/,$(HF_FILES))
	$(PYTHON) $(NQM_DIR)/tools/convert.py \
		--quant q4 \
		--pretok qwen2 \
		--name Qwen2.5-1.5B-Instruct \
		$(HF_MODEL_DIR) $@

model: model-download model-convert

clean:
	rm -f $(APP).elf
	cd $(NQM_DIR) && cargo clean --release

.PHONY: all nqm-build install clean model model-download model-convert model-install