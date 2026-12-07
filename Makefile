.DEFAULT_GOAL := all
.PHONY: all build debug test install uninstall run launcher settings appimage arch deb rpm flatpak flatpak-build bump release run-flatpak update payload-status payload-rollback submodules clean clean-all help

BUILD_DIR         ?= build-rel
DEBUG_DIR         ?= build
BINARY            := $(BUILD_DIR)/tools/run/nightcap
UPDATER           := $(BUILD_DIR)/tools/update/nightcap-updater
JOBS              := $(shell nproc)
PREFIX            ?= /usr
DIST              ?= dist
APPIMAGE          ?= $(DIST)/Nightcap-Mac-x86_64.AppImage
APPIMAGE_FLAGS    ?=
FEDORA            ?= 44 45
FLATPAK_BUILD_DIR ?= build-flatpak
FLATPAK_MANIFEST  ?= packaging/flatpak/io.github.CoderDayton.nightcap-mac.yml

define build_tree
	@git submodule update --init --recursive
	@cmake -S . -B "$(1)" -G Ninja \
		-DCMAKE_BUILD_TYPE="$(2)" \
		-DBUILD_TESTING="$(3)" \
		-DCMAKE_INSTALL_PREFIX="$(PREFIX)" \
		-DCMAKE_INSTALL_LIBDIR=lib \
		-DCMAKE_EXPORT_COMPILE_COMMANDS=ON
	@cmake --build "$(1)" -j"$(JOBS)"
endef

all: build ## Release build

build: ## Release build in build-rel/, ready for make install
	$(call build_tree,$(BUILD_DIR),Release,OFF)

debug: ## Debug build with tests in build/
	$(call build_tree,$(DEBUG_DIR),Debug,ON)

test: debug ## Build and run the test suite
	@ctest --test-dir "$(DEBUG_DIR)" --output-on-failure -j"$(JOBS)"

install: ## Install the Release build (sudo make install; DESTDIR stages it)
	@case "$(PREFIX)" in "$(HOME)"|"$(HOME)"/*) \
		echo "PREFIX=$(PREFIX) would replace Nightcap 0.x's menu entry; use PREFIX=/usr"; exit 1;; esac
	@cmake --install "$(BUILD_DIR)" --prefix "$(PREFIX)"

uninstall: ## Remove what make install put in place (sudo make uninstall)
	@test -f "$(BUILD_DIR)/install_manifest.txt" || { echo "nothing installed from $(BUILD_DIR)"; exit 1; }
	@xargs -r -d '\n' rm -fv -- < "$(BUILD_DIR)/install_manifest.txt"

run: build ## Update and run the client from the Release build (real config and data)
	@$(BINARY) --play

launcher: build ## Open the launcher from the Release build
	@$(BINARY) --launcher

settings: build ## Open the launcher's Settings from the Release build
	@$(BINARY) --settings

appimage: build ## AppImage from the Release build (needs quick-sharun)
	@packaging/appimage/build.sh --build-dir "$(BUILD_DIR)" --appimage "$(APPIMAGE)" $(APPIMAGE_FLAGS)

arch: ## Arch package of this checkout, written to dist/
	@env -C packaging/arch PKGDEST="$(abspath $(DIST))" NIGHTCAP_SOURCE_DIR="$(CURDIR)" makepkg -f

deb: ## Ubuntu 26.04 DEB of this checkout, built in a container, written to dist/
	@packaging/distro/build.sh --distro ubuntu-26.04 --out "$(DIST)"

rpm: ## Fedora RPMs of this checkout (FEDORA="44 45"), built in containers, written to dist/
	@for v in $(FEDORA); do packaging/distro/build.sh --distro fedora-$$v --out "$(DIST)" || exit 1; done

flatpak: ## Build and install the Flatpak for this user
	@flatpak-builder --user --install --force-clean "$(FLATPAK_BUILD_DIR)" "$(FLATPAK_MANIFEST)"

flatpak-build: ## Build the Flatpak without installing it
	@flatpak-builder --force-clean "$(FLATPAK_BUILD_DIR)" "$(FLATPAK_MANIFEST)"

bump: ## Set the release version (VERSION=X.Y.Z required, SUMMARY="..." adds an app store note)
	@test -n "$(VERSION)" || { echo "usage: make bump VERSION=X.Y.Z [SUMMARY=...]"; exit 1; }
	@packaging/release/bump-version.sh "$(VERSION)" $(if $(SUMMARY),--summary "$(SUMMARY)")

release: ## Build and check a release (VERSION=X.Y.Z required, PUBLISH=1 tags, uploads and pushes the AUR packages)
	@test -n "$(VERSION)" || { echo "usage: make release VERSION=X.Y.Z [PUBLISH=1]"; exit 1; }
	@packaging/release/release.sh --version "$(VERSION)" $(if $(OUT),--out "$(OUT)") $(if $(ONLY),--only "$(ONLY)") $(if $(PUBLISH),--publish)

run-flatpak: ## Run the installed Flatpak
	@flatpak run io.github.CoderDayton.nightcap-mac

update: build ## Download and check the latest Roblox client
	@$(UPDATER) update

payload-status: build ## Show the current and previous client builds
	@$(UPDATER) status

payload-rollback: build ## Go back to the previous client build
	@$(UPDATER) rollback

submodules: ## Fetch git submodules (Vulkan-Headers)
	@git submodule update --init --recursive

clean: ## Remove the Release build directory
	rm -rf $(BUILD_DIR)

clean-all: ## Remove the Release and Debug build directories
	rm -rf $(BUILD_DIR) $(DEBUG_DIR)

help: ## Show available targets
	@grep -E '^[a-zA-Z_-]+:.*##' $(MAKEFILE_LIST) \
		| awk 'BEGIN {FS = ":.*## "}; {printf "  \033[36m%-18s\033[0m %s\n", $$1, $$2}'
