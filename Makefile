MODULE_DIRS ?= modules examples/modules
ENABLED_MODULES ?=
HARMONY_DIR ?= harmony_shell

.PHONY: help host xcode harmony-prepare clean

help:
	@echo "UniCxx build targets:"
	@echo "  make host              Build host libraries, UniCxx.framework (macOS), and run ctest"
	@echo "  make xcode             Generate build_xcode/UniCxx.xcodeproj"
	@echo "  make harmony-prepare   Generate ArkTS types/ets and build-profile.json5 in-place in $(HARMONY_DIR)"
	@echo "  make clean             Remove build directories (build, build_xcode, build_tools)"

host:
	cmake -B build -DUNICXX_BUILD_TESTS=ON
	cmake --build build --parallel
	ctest --test-dir build --output-on-failure

xcode:
	cmake -G Xcode -B build_xcode -DUNICXX_BUILD_TESTS=ON

harmony-prepare:
	@chmod +x tools/scripts/prepare_harmony.sh
	MODULE_DIRS="$(MODULE_DIRS)" ENABLED_MODULES="$(ENABLED_MODULES)" HARMONY_DIR="$(HARMONY_DIR)" \
		bash tools/scripts/prepare_harmony.sh

clean:
	@if [ -f "$(HARMONY_DIR)/libunicxx/.unicxx_harmony_manifest.txt" ]; then \
		while IFS= read -r rel; do [ -n "$$rel" ] && rm -f "$(HARMONY_DIR)/$$rel"; done < "$(HARMONY_DIR)/libunicxx/.unicxx_harmony_manifest.txt"; \
		rm -f "$(HARMONY_DIR)/libunicxx/.unicxx_harmony_manifest.txt"; \
	fi
	rm -rf build build_xcode build_tools "$(HARMONY_DIR)/libunicxx/.cxx"
