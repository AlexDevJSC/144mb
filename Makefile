# SPDX-License-Identifier: MIT
# Lab 1.0 retains only the end of each phase log. Capture the full
# regression invocation (including its prerequisites), then print a bounded
# omission report at the end. Do not recurse for normal builds or inner make.
ifeq ($(HOME),/home/lab)
ifneq ($(filter check,$(MAKECMDGOALS)),)
ifneq ($(NT_LAB_REGRESSION_INNER),1)
NT_LAB_REGRESSION_WRAPPER := 1
endif
endif
endif
ifeq ($(NT_LAB_REGRESSION_WRAPPER),1)
.PHONY: $(MAKECMDGOALS) nt-lab-regression-report
$(MAKECMDGOALS): nt-lab-regression-report
nt-lab-regression-report:
	+bash scripts/run-lab-regression.sh $(MAKE) NT_LAB_REGRESSION_INNER=1 --output-sync=target $(MAKECMDGOALS)
else
BUILD_DIR ?= build
# Lab 1.0 extracts git archive into an offline /work tree, HOME=/home/lab.
# Prepare a revision-local provider before any build-directory target, and
# keep every lab process on it. Do not rely on an installed RPM or on network.
ifeq ($(HOME),/home/lab)
NTSDL25_OFFLINE_LAB := 1
export NTSDL25_PROVIDER_DIR := $(abspath $(BUILD_DIR)/nt-sdl25)
export LD_LIBRARY_PATH := $(NTSDL25_PROVIDER_DIR)
unexport LD_PRELOAD SDL_DYNAMIC_API SDL3_DYNAMIC_API
endif
PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin
CFLAGS ?= -O2 -g
WARN_CFLAGS = -std=c17 -Wall -Wextra -Wpedantic -Werror
INCLUDES = -Iinclude
PE_INCLUDES = $(INCLUDES) -Isrc/pe
MINGW_CC ?= x86_64-w64-mingw32-gcc
MINGW_DLLTOOL ?= x86_64-w64-mingw32-dlltool
PKG_CONFIG ?= pkg-config
DESKTOP_CFLAGS ?= $(shell $(PKG_CONFIG) --cflags sdl2)
DESKTOP_LIBS ?= $(shell $(PKG_CONFIG) --libs sdl2)
GDI_CFLAGS ?= $(shell $(PKG_CONFIG) --cflags cairo)
GDI_LIBS ?= $(shell $(PKG_CONFIG) --libs cairo)
FFI_CFLAGS ?= $(shell $(PKG_CONFIG) --cflags libffi)
FFI_LIBS ?= $(shell $(PKG_CONFIG) --libs libffi)
IMAGE_CFLAGS ?= $(shell $(PKG_CONFIG) --cflags SDL2_image 2>/dev/null)
IMAGE_LIBS ?= $(shell $(PKG_CONFIG) --libs SDL2_image 2>/dev/null)
VKD3D_PACKAGES = 'libvkd3d >= 1.2' 'libvkd3d-utils >= 1.2' vulkan
VKD3D_CFLAGS ?= $(patsubst -I%,-isystem %,$(shell $(PKG_CONFIG) --cflags $(VKD3D_PACKAGES) 2>/dev/null))
VKD3D_LIBS ?= $(shell $(PKG_CONFIG) --libs $(VKD3D_PACKAGES) 2>/dev/null)
ICU_CFLAGS ?= $(shell $(PKG_CONFIG) --cflags icu-uc)
ICU_LIBS ?= $(shell $(PKG_CONFIG) --libs icu-uc)
FAUDIO_CFLAGS ?= $(shell $(PKG_CONFIG) --cflags FAudio 2>/dev/null)
FAUDIO_LIBS ?= $(shell $(PKG_CONFIG) --libs FAudio 2>/dev/null)
FUSE3_CFLAGS ?= $(shell $(PKG_CONFIG) --cflags fuse3 2>/dev/null)
FUSE3_LIBS ?= $(shell $(PKG_CONFIG) --libs fuse3 2>/dev/null)
ifneq ($(strip $(FUSE3_LIBS)),)
DOS83_FUSE_TARGET = $(BUILD_DIR)/nt-dos83-fuse
else
DOS83_FUSE_TARGET =
endif
RUNTIME_PARTS = guest_boundary guest_hardware_fault guest_async_apc exports system global_memory unicode crt crt_stdio guest_files fs4_remote nt_acl_engine nt_acl_storage nt_acl_policy guest_security user_folders process virtual_memory section_memory object_broker nt_core_information dynamic_tls environment sync threads fluid crypto winsock nls registry automation raw_input xinput_guest waveout_guest audio_endpoint directinput_guest exceptions exception_callbacks \
                gdi_memory printer menus menu_view messages desktop desktop_resources controls \
                dialogs file_dialogs clipboard guest_thread display_config child_process thread_broker_auth thread_broker_registry thread_broker_ipc thread_supervisor_control_server shell console
RUNTIME_OBJECTS = $(addprefix $(BUILD_DIR)/runtime-,$(addsuffix .o,$(RUNTIME_PARTS))) $(BUILD_DIR)/runtime-context.o $(BUILD_DIR)/counter.o $(BUILD_DIR)/runtime-thread-supervisor-core.o $(BUILD_DIR)/runtime-guest_boundary_import.o $(BUILD_DIR)/runtime-thread-supervisor-nt-bridge.o
RUNTIME_LIBS = -lm -ldl -lcrypto -pthread $(DESKTOP_LIBS) $(GDI_LIBS) $(FFI_LIBS) $(ICU_LIBS)
ifneq ($(strip $(FAUDIO_LIBS)),)
RUNTIME_PARTS += x3daudio xaudio_guest
RUNTIME_LIBS += $(FAUDIO_LIBS)
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-desktop.o: override CPPFLAGS += -DNT_HAVE_FAUDIO
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-x3daudio.o: src/runtime/x3daudio.h
$(BUILD_DIR)/runtime-x3daudio.o $(BUILD_DIR)/runtime-xaudio_guest.o: override CPPFLAGS += $(FAUDIO_CFLAGS)
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-desktop.o $(BUILD_DIR)/runtime-xaudio_guest.o: src/runtime/xaudio_guest.h
endif
ifneq ($(strip $(IMAGE_LIBS)),)
RUNTIME_PARTS += wic
RUNTIME_LIBS += $(IMAGE_LIBS)
$(BUILD_DIR)/runtime-exports.o: override CPPFLAGS += -DNT_HAVE_WIC
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-wic.o: src/runtime/wic.h
$(BUILD_DIR)/runtime-wic.o: src/runtime/user_folders.h src/runtime/winbase.h
$(BUILD_DIR)/runtime-wic.o: override CPPFLAGS += $(DESKTOP_CFLAGS) $(IMAGE_CFLAGS)
endif
ifneq ($(strip $(VKD3D_LIBS)),)
RUNTIME_PARTS += d3d12_linux dxgi_linux d3dcompiler dxcompiler streamline vulkan_guest
RUNTIME_LIBS += $(VKD3D_LIBS)
VKD3D_OBJECTS = $(addprefix $(BUILD_DIR)/runtime-,d3d12_linux.o dxgi_linux.o d3dcompiler.o dxcompiler.o streamline.o vulkan_guest.o)
$(BUILD_DIR)/runtime-exports.o: override CPPFLAGS += -DNT_HAVE_VKD3D
$(BUILD_DIR)/runtime-exports.o $(VKD3D_OBJECTS): src/runtime/graphics.h
$(VKD3D_OBJECTS): src/runtime/graphics_linux.h
$(BUILD_DIR)/runtime-vulkan_guest.o: src/runtime/vulkan_guest.h src/runtime/vulkan_transfer.inc src/runtime/vulkan_wsi_guest.inc src/runtime/vulkan_swap_guest.inc src/runtime/vulkan_image_guest.inc src/runtime/vulkan_compute_guest.inc src/runtime/desktop.h
$(BUILD_DIR)/runtime-vulkan_guest.o: override CPPFLAGS += $(DESKTOP_CFLAGS)
$(VKD3D_OBJECTS): override CPPFLAGS += $(VKD3D_CFLAGS)
$(BUILD_DIR)/runtime-dxgi_linux.o: override CPPFLAGS += $(DESKTOP_CFLAGS)
$(BUILD_DIR)/runtime-d3d12_linux.o: src/runtime/sync.h
$(BUILD_DIR)/runtime-dxgi_linux.o: src/runtime/dxgi_wsi.inc src/runtime/host_profile_policy.h src/runtime/desktop.h src/runtime/dxgi_readback.inc src/runtime/sync.h src/runtime/winfile.h
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-d3dcompiler.o $(BUILD_DIR)/runtime-dxcompiler.o: src/runtime/shader.h
$(BUILD_DIR)/runtime-d3dcompiler.o $(BUILD_DIR)/runtime-dxcompiler.o: src/runtime/winbase.h
$(BUILD_DIR)/runtime-dxcompiler.o: src/runtime/dxcompiler_path.h
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-streamline.o: src/runtime/streamline.h
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-vulkan_guest.o: src/runtime/vulkan_guest.h
endif
PE_IMPORT_HEADERS = src/pe/fixture_import.h src/pe/pe_bytes.h include/ntnative/runtime.h
PE_IMAGE_HEADERS = src/pe/image.h src/pe/pe_bytes.h include/ntnative/guest_thread.h
PE_FIXTURE_LDFLAGS = -Wl,--entry,import_fixture_entry,--subsystem,console,--no-insert-timestamp \
                     -Wl,--disable-reloc-section,--disable-dynamicbase,--strip-all
PE_FIXTURE_CFLAGS = -O2 -ffreestanding -nostdlib -fno-ident -fno-stack-protector \
                    -fno-asynchronous-unwind-tables -fno-unwind-tables

.DEFAULT_GOAL := all
.PHONY: check-fs-supervisor check-pe-lstrcmp check-audio-required check-pe-preflight check-pe-priority-boost all check check-object-broker check-dos83-mediator check-dos83-fuse check-pe check-pe-import check-pe-image check-pe-external check-pe-native check-pe-kernel-user check-pe-nt-io check-pe-core-objects check-pe-apc check-pe-dll-graph check-pe-native-core check-pe-named-events check-pe-veh check-pe-suspended-thread check-pe-thread-groups check-pe-priority-class check-pe-process-affinity check-pe-teb-tls check-pe-memory check-pe-displayconfig check-pe-console check-pe-graphics check-pe-shaders check-pe-wic check-pe-platform check-pe-seh check-pe-isolated check-desktop benchmark install
all: $(BUILD_DIR)/nt-native-probe $(BUILD_DIR)/pe-import-audit $(BUILD_DIR)/pe-isolated-run $(BUILD_DIR)/nt-vulkan-probe $(BUILD_DIR)/nt-dos83-mediator $(BUILD_DIR)/nt-dos83-landlock $(BUILD_DIR)/nt-object-broker $(DOS83_FUSE_TARGET)

.PHONY: check-thread-supervisor
# Experimental ptrace proof: separate from standard release and RPM targets.
check-thread-supervisor:
	BUILD_DIR="$(BUILD_DIR)" CFLAGS="$(CFLAGS)" CC="$(CC)" bash scripts/check-thread-supervisor.sh

# Controlled *real* PE32+ integration, still opt-in and never shipped.
# Uses the actual validated image loader and guest GS/TEB setup. This is
# a dedicated fixture ABI, not general Windows executable support.
$(BUILD_DIR)/supervisor-pe-fixture.elf.o: tests/pe/supervisor_pe_fixture.c tests/pe/supervisor_pe_shared.h include/ntnative/guest_boundary.h | $(BUILD_DIR)
	$(CC) $(INCLUDES) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) -fno-pie \
	    -fno-toplevel-reorder -fno-reorder-blocks-and-partition -c "$<" -o "$@"

$(BUILD_DIR)/supervisor-pe-fixture.coff.o: $(BUILD_DIR)/supervisor-pe-fixture.elf.o
	$(OBJCOPY) -j .text -O pe-x86-64 "$<" "$@"

$(BUILD_DIR)/supervisor-pe-fixture.exe: $(BUILD_DIR)/supervisor-pe-fixture.coff.o tests/pe/fixture.ld
	$(LD) -m i386pep -T tests/pe/fixture.ld --entry supervisor_pe_entry \
	    --subsystem console --no-insert-timestamp --disable-reloc-section \
	    --strip-all -o "$@" "$<"

$(BUILD_DIR)/supervisor-pe-thread-test: tests/pe/supervisor_pe_thread_test.c tests/pe/supervisor_pe_shared.h src/supervisor/nt_thread_supervisor.c src/supervisor/nt_thread_supervisor.h src/supervisor/nt_supervisor_nt_bridge.c src/supervisor/nt_supervisor_nt_bridge.h src/runtime/compat.h src/runtime/nt_services.h include/ntnative/guest_boundary.h src/pe/image.c src/pe/image.h src/runtime/guest_thread.c src/runtime/guest_boundary.c src/runtime/guest_boundary_import.S include/ntnative/guest_thread.h include/ntnative/guest_boundary_runtime.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/pe -Isrc/runtime -Isrc/supervisor -Itests/pe \
	    $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    tests/pe/supervisor_pe_thread_test.c src/supervisor/nt_thread_supervisor.c \
	    src/supervisor/nt_supervisor_nt_bridge.c src/pe/image.c src/runtime/guest_thread.c src/runtime/guest_boundary.c \
	    src/runtime/guest_boundary_import.S -pthread $(LDLIBS) -o "$@"

.PHONY: check-pe-thread-supervisor
check-pe-thread-supervisor: $(BUILD_DIR)/supervisor-pe-thread-test $(BUILD_DIR)/supervisor-pe-fixture.exe
	timeout 20s $(BUILD_DIR)/supervisor-pe-thread-test $(BUILD_DIR)/supervisor-pe-fixture.exe

# Test-only, real PE32+ callback with an injected completion mismatch.
# Must prove that an already-mutated guest PC/XSTATE is never released.
$(BUILD_DIR)/supervisor-pe-apc-failure-test: tests/pe/supervisor_pe_thread_test.c tests/pe/supervisor_pe_shared.h src/supervisor/nt_thread_supervisor.c src/supervisor/nt_supervisor_nt_bridge.c src/pe/image.c src/runtime/guest_thread.c src/runtime/guest_boundary.c src/runtime/guest_boundary_import.S | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/pe -Isrc/runtime -Isrc/supervisor -Itests/pe \
	    $(WARN_CFLAGS) $(CFLAGS) -DNT_SUP_TEST_APC_FORCE_COMPLETION_MISMATCH=1 $(LDFLAGS) \
	    tests/pe/supervisor_pe_thread_test.c src/supervisor/nt_thread_supervisor.c \
	    src/supervisor/nt_supervisor_nt_bridge.c src/pe/image.c src/runtime/guest_thread.c src/runtime/guest_boundary.c \
	    src/runtime/guest_boundary_import.S -pthread $(LDLIBS) -o "$@"

.PHONY: check-pe-thread-supervisor-apc-failure
check-pe-thread-supervisor-apc-failure: $(BUILD_DIR)/supervisor-pe-apc-failure-test $(BUILD_DIR)/supervisor-pe-fixture.exe
	timeout 20s $(BUILD_DIR)/supervisor-pe-apc-failure-test $(BUILD_DIR)/supervisor-pe-fixture.exe

# Separate injection: corrupt the final XSTATE readback AFTER the real
# PE callback and both restoration writes have completed.
$(BUILD_DIR)/supervisor-pe-apc-xstate-failure-test: tests/pe/supervisor_pe_thread_test.c tests/pe/supervisor_pe_shared.h src/supervisor/nt_thread_supervisor.c src/supervisor/nt_supervisor_nt_bridge.c src/pe/image.c src/runtime/guest_thread.c src/runtime/guest_boundary.c src/runtime/guest_boundary_import.S | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/pe -Isrc/runtime -Isrc/supervisor -Itests/pe \
	    $(WARN_CFLAGS) $(CFLAGS) -DNT_SUP_TEST_APC_FORCE_RESTORE_XSTATE_MISMATCH=1 $(LDFLAGS) \
	    tests/pe/supervisor_pe_thread_test.c src/supervisor/nt_thread_supervisor.c \
	    src/supervisor/nt_supervisor_nt_bridge.c src/pe/image.c src/runtime/guest_thread.c src/runtime/guest_boundary.c \
	    src/runtime/guest_boundary_import.S -pthread $(LDLIBS) -o "$@"

.PHONY: check-pe-thread-supervisor-apc-xstate-failure
check-pe-thread-supervisor-apc-xstate-failure: $(BUILD_DIR)/supervisor-pe-apc-xstate-failure-test $(BUILD_DIR)/supervisor-pe-fixture.exe
	timeout 20s $(BUILD_DIR)/supervisor-pe-apc-xstate-failure-test $(BUILD_DIR)/supervisor-pe-fixture.exe

# Additional trust-boundary cases: cancellation before/after mutation,
# a disconnected supervisor-owned socket, asynchronous SIGUSR1 to a guest
# Linux TID, and a real PE UD2 CPU exception. No public APC hooks.
APC_GUARD_CASES := cancel disconnect signal spoof-ill exception exception-fpe exception-segv pre-cancel

define APC_GUARD_FIXTURE
$(BUILD_DIR)/supervisor-pe-apc-$(1)-test: tests/pe/supervisor_pe_thread_test.c tests/pe/supervisor_pe_shared.h src/supervisor/nt_thread_supervisor.c src/supervisor/nt_supervisor_nt_bridge.c src/pe/image.c src/runtime/guest_thread.c src/runtime/guest_boundary.c src/runtime/guest_boundary_import.S | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/pe -Isrc/runtime -Isrc/supervisor -Itests/pe \
	    $(WARN_CFLAGS) $(CFLAGS) -DNT_SUP_TEST_APC_$(2)=1 $(LDFLAGS) \
	    tests/pe/supervisor_pe_thread_test.c src/supervisor/nt_thread_supervisor.c \
	    src/supervisor/nt_supervisor_nt_bridge.c src/pe/image.c src/runtime/guest_thread.c src/runtime/guest_boundary.c \
	    src/runtime/guest_boundary_import.S -pthread $(LDLIBS) -o "$(BUILD_DIR)/supervisor-pe-apc-$(1)-test"
endef

$(eval $(call APC_GUARD_FIXTURE,cancel,CANCEL))
$(eval $(call APC_GUARD_FIXTURE,disconnect,DISCONNECT))
$(eval $(call APC_GUARD_FIXTURE,signal,SIGNAL))
$(eval $(call APC_GUARD_FIXTURE,spoof-ill,SPOOF_ILL))
$(eval $(call APC_GUARD_FIXTURE,exception,EXCEPTION))
$(eval $(call APC_GUARD_FIXTURE,exception-fpe,EXCEPTION_FPE))
$(eval $(call APC_GUARD_FIXTURE,exception-segv,EXCEPTION_SEGV))
$(eval $(call APC_GUARD_FIXTURE,pre-cancel,PRE_CANCEL))

# One reproducible acceptance target for the already public, bounded
# special-APC contract. The two backends remain DISTINCT:
# (a) real public QueueUserAPC2/NtQueueApcThreadEx over a trusted PE thread,
# (b) the experimental pidfd-pinned supervisor's failure/cancel quarantine.
# Passing the union does NOT establish NT-wide APC parity or prove the
# public queue is authorized to call the ptrace supervisor.
.PHONY: check-core4-public-special-apc-contract
check-core4-public-special-apc-contract: check-pe-async-special-apc check-pe-async-special-apc-seh \
    check-pe-thread-supervisor-apc-failure \
    check-pe-thread-supervisor-apc-xstate-failure \
    check-pe-thread-supervisor-apc-guards

.PHONY: check-pe-thread-supervisor-apc-guards
check-pe-thread-supervisor-apc-guards: $(addprefix $(BUILD_DIR)/supervisor-pe-apc-,$(addsuffix -test,$(APC_GUARD_CASES))) $(BUILD_DIR)/supervisor-pe-fixture.exe
	timeout 20s $(BUILD_DIR)/supervisor-pe-apc-cancel-test $(BUILD_DIR)/supervisor-pe-fixture.exe
	timeout 20s $(BUILD_DIR)/supervisor-pe-apc-disconnect-test $(BUILD_DIR)/supervisor-pe-fixture.exe
	timeout 20s $(BUILD_DIR)/supervisor-pe-apc-signal-test $(BUILD_DIR)/supervisor-pe-fixture.exe
	timeout 20s $(BUILD_DIR)/supervisor-pe-apc-spoof-ill-test $(BUILD_DIR)/supervisor-pe-fixture.exe
	timeout 20s $(BUILD_DIR)/supervisor-pe-apc-exception-test $(BUILD_DIR)/supervisor-pe-fixture.exe
	timeout 20s $(BUILD_DIR)/supervisor-pe-apc-exception-fpe-test $(BUILD_DIR)/supervisor-pe-fixture.exe
	timeout 20s $(BUILD_DIR)/supervisor-pe-apc-exception-segv-test $(BUILD_DIR)/supervisor-pe-fixture.exe
	timeout 20s $(BUILD_DIR)/supervisor-pe-apc-pre-cancel-test $(BUILD_DIR)/supervisor-pe-fixture.exe

# The order-only gate runs once per invocation even when BUILD_DIR exists.
# It is not executed during parse or make -n; source tampering blocks builds.
ifeq ($(NTSDL25_OFFLINE_LAB),1)
.PHONY: nt-sdl25-lab-provider
nt-sdl25-lab-provider:
	bash scripts/prepare-nt-sdl25-offline.sh "$(NTSDL25_PROVIDER_DIR)"
$(BUILD_DIR): | nt-sdl25-lab-provider
endif

$(BUILD_DIR):
	mkdir -p "$@"

$(BUILD_DIR)/counter.o: src/ntdll/counter.c include/ntnative/counter.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) $(WARN_CFLAGS) $(CFLAGS) -c $< -o "$@"

$(BUILD_DIR)/runtime-guest_boundary_import.o: src/runtime/guest_boundary_import.S | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) -c "$<" -o "$@"

$(BUILD_DIR)/runtime-thread-supervisor-nt-bridge.o: src/supervisor/nt_supervisor_nt_bridge.c src/supervisor/nt_supervisor_nt_bridge.h src/supervisor/nt_thread_supervisor.h src/runtime/nt_services.h src/runtime/compat.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/supervisor $(WARN_CFLAGS) $(CFLAGS) -pthread -c "$<" -o "$@"

$(BUILD_DIR)/runtime-thread-supervisor-core.o: src/supervisor/nt_thread_supervisor.c src/supervisor/nt_thread_supervisor.h include/ntnative/guest_boundary.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) $(WARN_CFLAGS) $(CFLAGS) -pthread -c "$<" -o "$@"

$(BUILD_DIR)/runtime-%.o: src/runtime/%.c src/runtime/compat.h include/ntnative/runtime.h include/ntnative/counter.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) $(WARN_CFLAGS) $(CFLAGS) -pthread -c "$<" -o "$@"

$(BUILD_DIR)/runtime-desktop.o $(BUILD_DIR)/runtime-messages.o $(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-clipboard.o: src/runtime/desktop.h
$(BUILD_DIR)/runtime-desktop.o $(BUILD_DIR)/runtime-clipboard.o: override CPPFLAGS += $(DESKTOP_CFLAGS)
$(BUILD_DIR)/runtime-desktop.o $(BUILD_DIR)/runtime-menus.o $(BUILD_DIR)/runtime-menu_view.o: src/runtime/menu_view.h
$(BUILD_DIR)/runtime-menus.o $(BUILD_DIR)/runtime-menu_view.o: override CPPFLAGS += $(DESKTOP_CFLAGS)
$(BUILD_DIR)/runtime-menu_view.o: override CPPFLAGS += $(GDI_CFLAGS)
$(BUILD_DIR)/runtime-desktop.o $(BUILD_DIR)/runtime-desktop_resources.o $(BUILD_DIR)/runtime-controls.o \
    $(BUILD_DIR)/runtime-dialogs.o $(BUILD_DIR)/runtime-exports.o: src/runtime/desktop_resources.h
$(BUILD_DIR)/runtime-desktop_resources.o: src/pe/pe_bytes.h
$(BUILD_DIR)/runtime-desktop_resources.o $(BUILD_DIR)/runtime-controls.o: override CPPFLAGS += $(DESKTOP_CFLAGS)
$(BUILD_DIR)/runtime-controls.o: override CPPFLAGS += $(GDI_CFLAGS)
$(BUILD_DIR)/runtime-desktop.o $(BUILD_DIR)/runtime-controls.o $(BUILD_DIR)/runtime-dialogs.o \
    $(BUILD_DIR)/runtime-file_dialogs.o $(BUILD_DIR)/runtime-messages.o $(BUILD_DIR)/runtime-exports.o: src/runtime/dialogs.h
$(BUILD_DIR)/runtime-gdi_memory.o: override CPPFLAGS += $(GDI_CFLAGS)
$(BUILD_DIR)/runtime-crt_stdio.o: override CPPFLAGS += $(FFI_CFLAGS)
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-guest_files.o $(BUILD_DIR)/runtime-user_folders.o \
    $(BUILD_DIR)/runtime-file_dialogs.o: src/runtime/user_folders.h

$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-guest_files.o $(BUILD_DIR)/runtime-crt.o \
    $(BUILD_DIR)/runtime-process.o $(BUILD_DIR)/runtime-system.o $(BUILD_DIR)/runtime-fluid.o \
    $(BUILD_DIR)/runtime-threads.o $(BUILD_DIR)/runtime-environment.o $(BUILD_DIR)/runtime-global_memory.o \
    $(BUILD_DIR)/runtime-exceptions.o: src/runtime/winbase.h
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-threads.o $(BUILD_DIR)/runtime-sync.o \
    $(BUILD_DIR)/runtime-guest_files.o: src/runtime/sync.h
$(BUILD_DIR)/runtime-guest_files.o: override CPPFLAGS += $(ICU_CFLAGS)
$(BUILD_DIR)/runtime-guest_files.o: src/runtime/dos83_alias.inc src/runtime/dos83_wal.inc src/runtime/junctions.inc src/runtime/junction_control.inc
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-guest_files.o $(BUILD_DIR)/runtime-virtual_memory.o $(BUILD_DIR)/runtime-section_memory.o: src/runtime/section_memory.h
$(BUILD_DIR)/runtime-section_memory.o $(BUILD_DIR)/runtime-threads.o $(BUILD_DIR)/runtime-object_broker.o: src/runtime/object_broker.h
$(BUILD_DIR)/runtime-exports.o: src/runtime/dynamic_tls.h
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-guest_thread.o $(BUILD_DIR)/runtime-threads.o \
    $(BUILD_DIR)/runtime-guest_boundary.o: include/ntnative/guest_boundary_runtime.h
$(BUILD_DIR)/runtime-exports.o: src/runtime/nt_core_information.h
$(BUILD_DIR)/runtime-threads.o: include/ntnative/guest_thread.h
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-system.o $(BUILD_DIR)/runtime-threads.o \
    $(BUILD_DIR)/runtime-guest_files.o: src/runtime/nt_services.h
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-guest_thread.o: include/ntnative/guest_thread.h
$(BUILD_DIR)/runtime-dynamic_tls.o: src/runtime/dynamic_tls.h include/ntnative/guest_thread.h
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-threads.o $(BUILD_DIR)/runtime-child_process.o: src/runtime/child_process.h
$(BUILD_DIR)/runtime-child_process.o: src/runtime/winbase.h src/runtime/winfile.h src/pe/pe_bytes.h
$(BUILD_DIR)/runtime-threads.o $(BUILD_DIR)/runtime-thread_broker_registry.o: src/runtime/thread_broker_registry.h src/runtime/thread_broker_auth.h
$(BUILD_DIR)/runtime-thread_broker_auth.o: src/runtime/thread_broker_auth.h
$(BUILD_DIR)/runtime-thread_broker_ipc.o $(BUILD_DIR)/runtime-threads.o $(BUILD_DIR)/runtime-child_process.o: src/runtime/thread_broker_ipc.h
$(BUILD_DIR)/runtime-guest_boundary.o: include/ntnative/guest_boundary_runtime.h
$(BUILD_DIR)/runtime-threads.o: src/runtime/thread_broker_ipc.h
$(BUILD_DIR)/runtime-thread_supervisor_control_server.o: src/runtime/thread_supervisor_control_server.h src/supervisor/nt_supervisor_nt_bridge.h src/runtime/thread_broker_ipc.h
$(BUILD_DIR)/runtime-thread_broker_ipc.o: src/runtime/thread_broker_registry.h src/supervisor/nt_thread_supervisor.h include/ntnative/guest_boundary.h include/ntnative/guest_boundary_runtime.h
$(BUILD_DIR)/runtime-process.o: src/runtime/thread_broker_ipc.h src/runtime/thread_broker_registry.h src/runtime/thread_broker_auth.h include/ntnative/guest_boundary_runtime.h
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-shell.o: src/runtime/shell.h
$(BUILD_DIR)/runtime-shell.o: src/runtime/child_process.h src/runtime/dialogs.h src/runtime/winfile.h
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-guest_files.o $(BUILD_DIR)/runtime-dialogs.o \
    $(BUILD_DIR)/runtime-console.o: src/runtime/console.h
$(BUILD_DIR)/runtime-console.o: src/runtime/dialogs.h src/runtime/windesktop.h src/runtime/winbase.h src/runtime/winfile.h
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-guest_files.o: src/runtime/winfile.h src/runtime/fs4_remote.h
$(BUILD_DIR)/runtime-process.o: src/runtime/winfile.h include/ntnative/guest_thread.h
$(BUILD_DIR)/runtime-virtual_memory.o: src/runtime/virtual_memory.h
$(BUILD_DIR)/runtime-nt_core_information.o: src/runtime/nt_core_information.h src/runtime/virtual_memory.h include/ntnative/guest_thread.h
$(BUILD_DIR)/runtime-exception_callbacks.o $(BUILD_DIR)/runtime-exceptions.o $(BUILD_DIR)/runtime-exports.o: src/runtime/exception_callbacks.h
$(BUILD_DIR)/runtime-process.o $(BUILD_DIR)/runtime-exports.o: src/runtime/virtual_memory.h
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-fluid.o: src/runtime/fluid_api.h
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-crypto.o: src/runtime/crypto.h
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-winsock.o: src/runtime/winsock.h
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-nls.o: src/runtime/nls.h
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-gdi_memory.o: src/runtime/gdi_ext.h
$(BUILD_DIR)/runtime-gdi_memory.o: src/runtime/desktop.h
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-registry.o: src/runtime/registry.h
$(BUILD_DIR)/runtime-registry.o: src/runtime/winbase.h src/runtime/winfile.h src/runtime/fs4_remote.h src/runtime/registry_mutation.inc
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-desktop.o $(BUILD_DIR)/runtime-raw_input.o: src/runtime/raw_input.h
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-display_config.o: src/runtime/display_config.h
$(BUILD_DIR)/runtime-display_config.o: override CPPFLAGS += $(DESKTOP_CFLAGS)
$(BUILD_DIR)/runtime-raw_input.o: src/runtime/windesktop.h
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-dialogs.o: src/runtime/task_dialog.h

$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-desktop.o $(BUILD_DIR)/runtime-desktop_resources.o \
    $(BUILD_DIR)/runtime-clipboard.o $(BUILD_DIR)/runtime-messages.o: src/runtime/windesktop.h

$(BUILD_DIR)/runtime-context.o: src/runtime/context.S | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) -c "$<" -o "$@"

$(BUILD_DIR)/pe-import-audit: src/tools/pe_import_audit.c src/pe/imports.c $(RUNTIME_OBJECTS) \
    src/pe/imports.h src/pe/pe_bytes.h include/ntnative/runtime.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(PE_INCLUDES) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

$(BUILD_DIR)/nt-vulkan-probe: src/tools/vulkan_probe.c src/runtime/vulkan_probe.c include/ntnative/vulkan_probe.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    src/tools/vulkan_probe.c src/runtime/vulkan_probe.c -ldl $(LDLIBS) -o "$@"

$(BUILD_DIR)/vulkan-probe-test: tests/vulkan_probe_test.c src/runtime/vulkan_probe.c include/ntnative/vulkan_probe.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    tests/vulkan_probe_test.c src/runtime/vulkan_probe.c -ldl $(LDLIBS) -o "$@"

$(BUILD_DIR)/vk-mock/libvulkan.so.1: tests/vulkan_mock_loader.c | $(BUILD_DIR)
	mkdir -p "$(dir $@)"
	$(CC) $(CPPFLAGS) $(WARN_CFLAGS) $(CFLAGS) -fPIC -shared "$<" $(LDFLAGS) -o "$@"

$(BUILD_DIR)/nt-native-probe: src/tools/counter_probe.c $(BUILD_DIR)/counter.o | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) $^ $(LDLIBS) -o "$@"

$(BUILD_DIR)/counter-test: tests/counter_test.c $(BUILD_DIR)/counter.o | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) $^ \
	    -Wl,--wrap=clock_gettime $(LDLIBS) -o "$@"

$(BUILD_DIR)/guest-thread-test: tests/guest_thread_test.c src/runtime/guest_thread.c src/runtime/guest_boundary.c src/runtime/guest_boundary_import.S include/ntnative/guest_thread.h include/ntnative/guest_boundary_runtime.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    tests/guest_thread_test.c src/runtime/guest_thread.c src/runtime/guest_boundary.c \
	    src/runtime/guest_boundary_import.S -pthread $(LDLIBS) -o "$@"

$(BUILD_DIR)/guest-profile-test: tests/guest_profile_test.c src/tools/guest_profile.c src/tools/guest_profile.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) -Isrc/tools $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    tests/guest_profile_test.c src/tools/guest_profile.c $(LDLIBS) -o "$@"

$(BUILD_DIR)/native-audio-test: tests/native_audio_test.c $(RUNTIME_OBJECTS) src/runtime/compat.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

# Required Fedora runtime audio gate: optional make check remains portable
# but this explicitly fails if libfluidsynth.so.3 cannot be loaded.
check-audio-required: $(BUILD_DIR)/native-audio-test
	NT_REQUIRE_FLUIDSYNTH=1 $(BUILD_DIR)/native-audio-test

$(BUILD_DIR)/console-test: tests/console_test.c $(RUNTIME_OBJECTS) src/runtime/console.h src/runtime/winfile.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

$(BUILD_DIR)/process-thread-test: tests/process_thread_test.c $(RUNTIME_OBJECTS) src/runtime/sync.h src/runtime/nt_services.h src/runtime/child_process.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

$(BUILD_DIR)/inherited-file-test: tests/inherited_file_test.c $(RUNTIME_OBJECTS) src/runtime/winfile.h src/runtime/child_process.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

$(BUILD_DIR)/thread-affinity-test: tests/thread_affinity_test.c $(RUNTIME_OBJECTS) src/runtime/sync.h src/runtime/nt_services.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

$(BUILD_DIR)/thread-group-affinity-test: tests/thread_group_affinity_test.c $(RUNTIME_OBJECTS) src/runtime/sync.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

$(BUILD_DIR)/dynamic-priority-boost-test: tests/dynamic_priority_boost_test.c $(RUNTIME_OBJECTS) src/runtime/sync.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

$(BUILD_DIR)/process-priority-class-test: tests/process_priority_class_test.c $(RUNTIME_OBJECTS) src/runtime/sync.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

$(BUILD_DIR)/process-priority-multithread-test: tests/process_priority_multithread_test.c $(RUNTIME_OBJECTS) src/runtime/sync.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

$(BUILD_DIR)/priority-boost-boundary-test: tests/priority_boost_boundary_test.c $(RUNTIME_OBJECTS) src/runtime/sync.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

$(BUILD_DIR)/process-affinity-mask-test: tests/process_affinity_mask_test.c $(RUNTIME_OBJECTS) src/runtime/sync.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

$(BUILD_DIR)/process-group-inheritance-test: tests/process_group_inheritance_test.c $(RUNTIME_OBJECTS) src/runtime/sync.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

$(BUILD_DIR)/process-group-synthetic-80cpu-test: tests/process_group_synthetic_80cpu_test.c $(RUNTIME_OBJECTS) src/runtime/sync.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) -Wl,--wrap=sched_getaffinity \
	    -Wl,--wrap=pthread_getaffinity_np -Wl,--wrap=pthread_setaffinity_np \
	    -Wl,--wrap=sched_getcpu $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

$(BUILD_DIR)/external-thread-boundary-test: tests/external_thread_boundary_test.c $(RUNTIME_OBJECTS) src/runtime/sync.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

$(BUILD_DIR)/thread-broker-auth-test: tests/thread_broker_auth_test.c src/runtime/thread_broker_auth.c src/runtime/thread_broker_auth.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c,$^) -o "$@"

$(BUILD_DIR)/thread-broker-registry-test: tests/thread_broker_registry_test.c src/runtime/thread_broker_registry.c src/runtime/thread_broker_auth.c src/runtime/thread_broker_registry.h src/runtime/thread_broker_auth.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c,$^) -pthread -o "$@"

$(BUILD_DIR)/thread-broker-ipc-test: tests/thread_broker_ipc_test.c src/runtime/thread_broker_ipc.c src/runtime/thread_broker_registry.c src/runtime/thread_broker_auth.c src/supervisor/nt_thread_supervisor.c src/supervisor/nt_supervisor_nt_bridge.c src/runtime/thread_supervisor_control_server.c src/runtime/guest_boundary.c src/runtime/guest_boundary_import.S src/runtime/thread_broker_ipc.h src/runtime/thread_broker_registry.h src/runtime/thread_broker_auth.h src/supervisor/nt_thread_supervisor.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.S,$^) -pthread -o "$@"

# Kernel-directed APC smoke test using the actual production AMD64
# register/FXSAVE restore assembly. No PE loader or desktop required.
$(BUILD_DIR)/guest-async-apc-signal-test: tests/guest_async_apc_signal_test.c src/runtime/guest_async_apc.c src/runtime/guest_async_apc.h src/runtime/context.S | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    tests/guest_async_apc_signal_test.c src/runtime/guest_async_apc.c \
	    src/runtime/context.S -pthread -o "$@"

.PHONY: check-guest-async-apc-signal
check-guest-async-apc-signal: $(BUILD_DIR)/guest-async-apc-signal-test
	timeout 15s $(BUILD_DIR)/guest-async-apc-signal-test

check: check-guest-async-apc-signal

# Pure, host-only Linux signal/NTSTATUS classifier. Link without the
# real Windows runtime so spoofing and access-bit regressions fail loudly.
$(BUILD_DIR)/guest-hardware-fault-test: tests/guest_hardware_fault_test.c src/runtime/guest_hardware_fault.c src/runtime/guest_hardware_fault.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    tests/guest_hardware_fault_test.c src/runtime/guest_hardware_fault.c -pthread -o "$@"

$(BUILD_DIR)/guest-hardware-fault-signal-test: tests/guest_hardware_fault_signal_test.c src/runtime/guest_hardware_fault.c src/runtime/guest_hardware_fault.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    tests/guest_hardware_fault_signal_test.c src/runtime/guest_hardware_fault.c -DNT_HARDWARE_SIGNAL_TEST_DIAGNOSTICS -pthread -o "$@"

.PHONY: check-hardware-fault-classifier check-hardware-fault-signals
check-hardware-fault-classifier: $(BUILD_DIR)/guest-hardware-fault-test
	timeout 10s $(BUILD_DIR)/guest-hardware-fault-test

check-hardware-fault-signals: $(BUILD_DIR)/guest-hardware-fault-signal-test
	timeout 15s $(BUILD_DIR)/guest-hardware-fault-signal-test

check: check-hardware-fault-classifier check-hardware-fault-signals

$(BUILD_DIR)/guest-boundary-cet-test: tests/guest_boundary_cet_test.c src/runtime/guest_boundary.c src/runtime/guest_boundary_import.S include/ntnative/guest_boundary_runtime.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) $(WARN_CFLAGS) $(CFLAGS) -DNT_TEST_FORCE_CET_SHSTK=1 $(LDFLAGS) \
	    tests/guest_boundary_cet_test.c src/runtime/guest_boundary.c \
	    src/runtime/guest_boundary_import.S -pthread -o "$@"

$(BUILD_DIR)/guest-boundary-import-test: tests/guest_boundary_import_test.c src/runtime/guest_boundary.c src/runtime/guest_boundary_import.S include/ntnative/guest_boundary_runtime.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    tests/guest_boundary_import_test.c src/runtime/guest_boundary.c \
	    src/runtime/guest_boundary_import.S -pthread -lm -o "$@"

.PHONY: check-guest-boundary
check-guest-boundary: $(BUILD_DIR)/guest-boundary-import-test $(BUILD_DIR)/guest-boundary-cet-test
	timeout 20s $(BUILD_DIR)/guest-boundary-import-test
	timeout 10s $(BUILD_DIR)/guest-boundary-cet-test

# Direct fixture RAX writes must have the same verified rollback semantics
# as CONTEXT writes, including fatal isolation on an unprovable restore.
$(BUILD_DIR)/supervisor-rax-rollback-ok-test: tests/supervisor_rax_verify_test.c src/supervisor/nt_thread_supervisor.c src/supervisor/nt_thread_supervisor.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/supervisor $(WARN_CFLAGS) $(CFLAGS) \
	    -DNT_SUP_TEST_FORCE_RAX_VERIFY_MISMATCH=1 $(LDFLAGS) \
	    $(filter %.c,$^) -pthread -o "$@"

$(BUILD_DIR)/supervisor-rax-rollback-fatal-test: tests/supervisor_rax_verify_test.c src/supervisor/nt_thread_supervisor.c src/supervisor/nt_thread_supervisor.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/supervisor $(WARN_CFLAGS) $(CFLAGS) \
	    -DNT_SUP_TEST_FORCE_RAX_VERIFY_MISMATCH=1 \
	    -DNT_SUP_TEST_FORCE_RAX_ROLLBACK_FAILURE=1 $(LDFLAGS) \
	    $(filter %.c,$^) -pthread -o "$@"

.PHONY: check-supervisor-rax-rollback
check-supervisor-rax-rollback: $(BUILD_DIR)/supervisor-rax-rollback-ok-test $(BUILD_DIR)/supervisor-rax-rollback-fatal-test
	timeout 20s $(BUILD_DIR)/supervisor-rax-rollback-ok-test
	timeout 20s $(BUILD_DIR)/supervisor-rax-rollback-fatal-test

# Separate test-only builds: fault hooks must never reach runtime objects.
$(BUILD_DIR)/supervisor-context-rollback-ok-test: tests/supervisor_context_rollback_fault_test.c src/supervisor/nt_thread_supervisor.c src/supervisor/nt_supervisor_nt_bridge.c src/runtime/guest_boundary.c src/runtime/guest_boundary_import.S src/supervisor/nt_supervisor_nt_bridge.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime -Isrc/supervisor $(WARN_CFLAGS) $(CFLAGS) \
	    -DNT_SUP_TEST_FORCE_GPR_VERIFY_MISMATCH=1 $(LDFLAGS) \
	    $(filter %.c %.S,$^) -pthread -o "$@"

$(BUILD_DIR)/supervisor-context-rollback-fatal-test: tests/supervisor_context_rollback_fault_test.c src/supervisor/nt_thread_supervisor.c src/supervisor/nt_supervisor_nt_bridge.c src/runtime/guest_boundary.c src/runtime/guest_boundary_import.S src/supervisor/nt_supervisor_nt_bridge.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime -Isrc/supervisor $(WARN_CFLAGS) $(CFLAGS) \
	    -DNT_SUP_TEST_FORCE_GPR_VERIFY_MISMATCH=1 \
	    -DNT_SUP_TEST_FORCE_GPR_ROLLBACK_FAILURE=1 $(LDFLAGS) \
	    $(filter %.c %.S,$^) -pthread -o "$@"

.PHONY: check-supervisor-context-rollback
check-supervisor-context-rollback: $(BUILD_DIR)/supervisor-context-rollback-ok-test $(BUILD_DIR)/supervisor-context-rollback-fatal-test
	timeout 20s $(BUILD_DIR)/supervisor-context-rollback-ok-test
	timeout 20s $(BUILD_DIR)/supervisor-context-rollback-fatal-test

# FP register writes are checked against a real kernel-regset readback;
# failures must either restore the original state or kill the pinned guest.
$(BUILD_DIR)/supervisor-fp-rollback-ok-test: tests/supervisor_context_rollback_fault_test.c src/supervisor/nt_thread_supervisor.c src/supervisor/nt_supervisor_nt_bridge.c src/runtime/guest_boundary.c src/runtime/guest_boundary_import.S src/supervisor/nt_supervisor_nt_bridge.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime -Isrc/supervisor $(WARN_CFLAGS) $(CFLAGS) \
	    -DNT_SUP_TEST_FORCE_FP_VERIFY_MISMATCH=1 $(LDFLAGS) \
	    $(filter %.c %.S,$^) -pthread -o "$@"

$(BUILD_DIR)/supervisor-fp-rollback-fatal-test: tests/supervisor_context_rollback_fault_test.c src/supervisor/nt_thread_supervisor.c src/supervisor/nt_supervisor_nt_bridge.c src/runtime/guest_boundary.c src/runtime/guest_boundary_import.S src/supervisor/nt_supervisor_nt_bridge.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime -Isrc/supervisor $(WARN_CFLAGS) $(CFLAGS) \
	    -DNT_SUP_TEST_FORCE_FP_VERIFY_MISMATCH=1 \
	    -DNT_SUP_TEST_FORCE_FP_ROLLBACK_FAILURE=1 $(LDFLAGS) \
	    $(filter %.c %.S,$^) -pthread -o "$@"

.PHONY: check-supervisor-fp-rollback
check-supervisor-fp-rollback: $(BUILD_DIR)/supervisor-fp-rollback-ok-test $(BUILD_DIR)/supervisor-fp-rollback-fatal-test
	timeout 20s $(BUILD_DIR)/supervisor-fp-rollback-ok-test
	timeout 20s $(BUILD_DIR)/supervisor-fp-rollback-fatal-test

# Mixed INTEGER + legacy FXSAVE dual-regset transaction. The
# verification mismatch is injected only in the supervisor test build:
# successful compensation must restore BOTH original kernel regsets;
# a forced rollback failure must quarantine and kill only the pidfd
# anchored child, never PTRACE_CONT or DETACH an unknown guest.
$(BUILD_DIR)/supervisor-mixed-rollback-ok-test: tests/supervisor_context_rollback_fault_test.c src/supervisor/nt_thread_supervisor.c src/supervisor/nt_supervisor_nt_bridge.c src/runtime/guest_boundary.c src/runtime/guest_boundary_import.S src/supervisor/nt_supervisor_nt_bridge.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime -Isrc/supervisor $(WARN_CFLAGS) $(CFLAGS) \
	    -DNT_SUP_TEST_FORCE_MIXED_VERIFY_MISMATCH=1 $(LDFLAGS) \
	    $(filter %.c %.S,$^) -pthread -o "$@"

$(BUILD_DIR)/supervisor-mixed-rollback-fatal-test: tests/supervisor_context_rollback_fault_test.c src/supervisor/nt_thread_supervisor.c src/supervisor/nt_supervisor_nt_bridge.c src/runtime/guest_boundary.c src/runtime/guest_boundary_import.S src/supervisor/nt_supervisor_nt_bridge.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime -Isrc/supervisor $(WARN_CFLAGS) $(CFLAGS) \
	    -DNT_SUP_TEST_FORCE_MIXED_VERIFY_MISMATCH=1 \
	    -DNT_SUP_TEST_FORCE_MIXED_ROLLBACK_FAILURE=1 $(LDFLAGS) \
	    $(filter %.c %.S,$^) -pthread -o "$@"

.PHONY: check-supervisor-mixed-rollback
check-supervisor-mixed-rollback: $(BUILD_DIR)/supervisor-mixed-rollback-ok-test $(BUILD_DIR)/supervisor-mixed-rollback-fatal-test
	timeout 20s $(BUILD_DIR)/supervisor-mixed-rollback-ok-test
	timeout 20s $(BUILD_DIR)/supervisor-mixed-rollback-fatal-test

$(BUILD_DIR)/supervisor-control-ipc-test: tests/supervisor_control_ipc_test.c src/runtime/thread_broker_ipc.c src/runtime/thread_broker_registry.c src/runtime/thread_broker_auth.c src/supervisor/nt_thread_supervisor.c src/supervisor/nt_supervisor_nt_bridge.c src/runtime/thread_supervisor_control_server.c src/runtime/guest_boundary.c src/runtime/guest_boundary_import.S src/runtime/thread_broker_ipc.h src/runtime/thread_supervisor_control_server.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime -Isrc/supervisor $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.S,$^) -pthread -o "$@"

.PHONY: check-supervisor-control-ipc
check-supervisor-control-ipc: $(BUILD_DIR)/supervisor-control-ipc-test
	timeout 35s $(BUILD_DIR)/supervisor-control-ipc-test

# Explicit fault build: delay ACK only after parent verified a real
# ptrace SET_CONTEXT. The child closes its authenticated channel during
# that precise gap; no such hook exists in production runtime objects.
$(BUILD_DIR)/supervisor-control-ipc-lost-ack-test: tests/supervisor_control_ipc_test.c src/runtime/thread_broker_ipc.c src/runtime/thread_broker_registry.c src/runtime/thread_broker_auth.c src/supervisor/nt_thread_supervisor.c src/supervisor/nt_supervisor_nt_bridge.c src/runtime/thread_supervisor_control_server.c src/runtime/guest_boundary.c src/runtime/guest_boundary_import.S src/runtime/thread_broker_ipc.h src/runtime/thread_supervisor_control_server.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime -Isrc/supervisor \
	    $(WARN_CFLAGS) $(CFLAGS) -DNT_BROKER_TEST_DELAY_CONTEXT_ACK=1 $(LDFLAGS) \
	    $(filter %.c %.S,$^) -pthread -o "$@"

.PHONY: check-supervisor-control-lost-ack
check-supervisor-control-lost-ack: $(BUILD_DIR)/supervisor-control-ipc-lost-ack-test
	timeout 25s $(BUILD_DIR)/supervisor-control-ipc-lost-ack-test

$(BUILD_DIR)/broker-transport-failure-test: tests/thread_broker_transport_failure_test.c src/runtime/thread_broker_ipc.c src/runtime/thread_broker_registry.c src/runtime/thread_broker_auth.c src/supervisor/nt_thread_supervisor.c src/supervisor/nt_supervisor_nt_bridge.c src/runtime/thread_supervisor_control_server.c src/runtime/guest_boundary.c src/runtime/guest_boundary_import.S src/runtime/thread_broker_ipc.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime -Isrc/supervisor $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.S,$^) -pthread -o "$@"

.PHONY: check-broker-transport-failure
check-broker-transport-failure: $(BUILD_DIR)/broker-transport-failure-test
	timeout 35s $(BUILD_DIR)/broker-transport-failure-test

$(BUILD_DIR)/supervisor-authenticated-ipc-test: tests/supervisor_authenticated_ipc_test.c src/runtime/thread_broker_ipc.c src/runtime/thread_broker_registry.c src/runtime/thread_broker_auth.c src/supervisor/nt_thread_supervisor.c src/supervisor/nt_supervisor_nt_bridge.c src/runtime/thread_supervisor_control_server.c src/runtime/guest_boundary.c src/runtime/guest_boundary_import.S src/runtime/thread_broker_ipc.h src/runtime/thread_broker_registry.h src/runtime/thread_broker_auth.h src/supervisor/nt_thread_supervisor.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.S,$^) -pthread -o "$@"

.PHONY: check-supervisor-authenticated-ipc
check-supervisor-authenticated-ipc: $(BUILD_DIR)/supervisor-authenticated-ipc-test
	timeout 25s $(BUILD_DIR)/supervisor-authenticated-ipc-test

$(BUILD_DIR)/runtime-supervisor-win32-test: tests/runtime_supervisor_win32_test.c $(RUNTIME_OBJECTS) src/runtime/sync.h include/ntnative/guest_boundary_runtime.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

.PHONY: check-runtime-supervisor-win32
check-runtime-supervisor-win32: $(BUILD_DIR)/runtime-supervisor-win32-test
	timeout 30s $(BUILD_DIR)/runtime-supervisor-win32-test

$(BUILD_DIR)/runtime-supervisor-launch-test: tests/runtime_supervisor_launch_test.c $(RUNTIME_OBJECTS) src/runtime/compat.h src/runtime/sync.h src/runtime/thread_broker_ipc.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

.PHONY: check-runtime-supervisor-launch
check-runtime-supervisor-launch: $(BUILD_DIR)/runtime-supervisor-launch-test
	timeout 25s $(BUILD_DIR)/runtime-supervisor-launch-test

$(BUILD_DIR)/runtime-test: tests/runtime_test.c $(RUNTIME_OBJECTS) include/ntnative/runtime.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

$(BUILD_DIR)/nt-object-broker: src/tools/nt_object_broker.c src/runtime/object_broker.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $< $(LDLIBS) -pthread -o "$@"

$(BUILD_DIR)/object-broker-test: tests/object_broker_test.c $(RUNTIME_OBJECTS) src/runtime/object_broker.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

check-object-broker: $(BUILD_DIR)/nt-object-broker $(BUILD_DIR)/object-broker-test
	sh tests/object_broker_smoke.sh "$(BUILD_DIR)/nt-object-broker" "$(BUILD_DIR)/object-broker-test"

$(BUILD_DIR)/object-broker-malformed-test: tests/object_broker_malformed_test.c src/runtime/object_broker.c src/runtime/object_broker.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    tests/object_broker_malformed_test.c src/runtime/object_broker.c -pthread $(LDLIBS) -o "$@"

.PHONY: check-object-broker-malformed
check-object-broker-malformed: $(BUILD_DIR)/object-broker-malformed-test
	timeout 15s "$(BUILD_DIR)/object-broker-malformed-test"

check: check-object-broker-malformed

$(BUILD_DIR)/section-memory-test: tests/section_memory_test.c $(RUNTIME_OBJECTS) src/runtime/section_memory.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

$(BUILD_DIR)/compat-batch-test: tests/compat_batch_test.c $(RUNTIME_OBJECTS) src/runtime/compat.h include/ntnative/runtime.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) -Wl,--wrap=clock_gettime -Wl,--wrap=pread $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

$(BUILD_DIR)/nt-dos83-landlock: src/tools/dos83_landlock.c | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) $< $(LDLIBS) -o "$@"

ifneq ($(strip $(FUSE3_LIBS)),)
$(BUILD_DIR)/nt-dos83-fuse: src/tools/dos83_fuse.c $(RUNTIME_OBJECTS) src/runtime/compat.h src/runtime/winfile.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(FUSE3_CFLAGS) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) $(FUSE3_LIBS) -o "$@"

$(BUILD_DIR)/fuse-mount-control: tests/fuse_mount_control.c | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(FUSE3_CFLAGS) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) "$<" $(FUSE3_LIBS) -o "$@"

check-dos83-fuse: $(BUILD_DIR)/nt-dos83-fuse $(BUILD_DIR)/nt-dos83-landlock $(BUILD_DIR)/nt-dos83-mediator $(BUILD_DIR)/fuse-mount-control
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_fuse_preflight.py
	sh tests/dos83_fuse_smoke.sh "$(BUILD_DIR)/nt-dos83-fuse"

check: check-dos83-fuse
else
.PHONY: check-dos83-fuse
check-dos83-fuse:
	@echo "SKIP P2.3 mounted-FUSE integration (libfuse3 build dependency unavailable)"; \
	    if [ "$${NT_DOS83_REQUIRE_PHYSICAL:-0}" = 1 ]; then exit 3; fi
check: check-dos83-fuse
endif

.PHONY: check-fuse-script-syntax
check-fuse-script-syntax:
	sh -n tests/dos83_fuse_smoke.sh
check: check-fuse-script-syntax

check-fs-supervisor:
	PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests -p 'test_fs_supervisor.py'

check: check-fs-supervisor

.PHONY: check-fs-backing-audit check-fs4-acceptance-gates
check-fs-backing-audit:
	PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests -p 'test_fs_backing_audit.py'

check-fs4-acceptance-gates:
	PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests -p 'test_fs4_acceptance_gate.py'

check: check-fs-backing-audit check-fs4-acceptance-gates

.PHONY: check-fs4-storage-service
check-fs4-storage-service:
	PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests -p 'test_nt_storage_service.py'

check: check-fs4-storage-service

.PHONY: check-fs4-readonly-session
check-fs4-readonly-session:
	PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests -p 'test_fs4_readonly_session.py'

check: check-fs4-readonly-session

# Trusted Win32 HANDLE service worker, no physical backing FD passed to PE.
$(BUILD_DIR)/nt-storage-handle-broker: src/tools/nt_storage_handle_broker.c $(RUNTIME_OBJECTS) src/runtime/winfile.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

.PHONY: check-fs4-fuse-staging-sigkill
check-fs4-fuse-staging-sigkill: $(BUILD_DIR)/nt-dos83-fuse $(BUILD_DIR)/nt-dos83-mediator
	PYTHONDONTWRITEBYTECODE=1 python3 tests/fs4_fuse_stage_sigkill.py \
	    "$(BUILD_DIR)/nt-dos83-fuse" "$(BUILD_DIR)/nt-dos83-mediator"

# Offline service-UID metadata callbacks: real WAL and OFD share leases,
# no fake FUSE mount in a runner without /dev/fuse.
.PHONY: check-fs4-fuse-metadata
check-fs4-fuse-metadata: $(BUILD_DIR)/nt-dos83-fuse
	PYTHONDONTWRITEBYTECODE=1 python3 tests/fs4_fuse_metadata_test.py "$(BUILD_DIR)/nt-dos83-fuse"

check: check-fs4-fuse-metadata

check: check-fs4-fuse-staging-sigkill

.PHONY: check-fs4-handle-broker
check-fs4-handle-broker: $(BUILD_DIR)/nt-storage-handle-broker
	PYTHONDONTWRITEBYTECODE=1 PYTHONWARNINGS=error::ResourceWarning python3 -W error::ResourceWarning tests/fs4_handle_broker_test.py "$(BUILD_DIR)/nt-storage-handle-broker"

check: check-fs4-handle-broker
.PHONY: check-fs4-security-metadata
check-fs4-security-metadata: $(BUILD_DIR)/nt-storage-handle-broker
	PYTHONDONTWRITEBYTECODE=1 PYTHONWARNINGS=error::ResourceWarning python3 -W error::ResourceWarning \
	    tests/fs4_security_metadata_test.py "$(BUILD_DIR)/nt-storage-handle-broker"

# Compatibility aliases: both legacy FS4 ACL suites are now exercised by
# the ONE canonical NT engine and ONE checksummed inode store.
.PHONY: check-fs4-acl-policy check-fs4-acl-storage
check-fs4-acl-policy: check-nt-acl-engine check-nt-acl-policy
check-fs4-acl-storage: check-nt-acl-storage
check: check-fs4-acl-policy check-fs4-acl-storage

check: check-fs4-security-metadata

# Win64 PE fixture imports kernel32 and advapi32; it runs through our
# normal PE loader, not Wine and not a native POSIX emulation shortcut.
$(BUILD_DIR)/fs4-security-metadata-fixture.exe: tests/pe/fs4_security_metadata_fixture.c | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" -ladvapi32 -lkernel32

.PHONY: check-pe-fs4-security-metadata
check-pe-fs4-security-metadata: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/fs4-security-metadata-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/fs4-security-metadata-fixture.exe

check: check-pe-fs4-security-metadata


# Only this broker variant contains deliberate SIGKILL hooks in its file
# runtime. Production HANDLE workers never compile the injection code.
$(BUILD_DIR)/nt-storage-handle-broker-crash: src/tools/nt_storage_handle_broker.c $(filter-out $(BUILD_DIR)/runtime-guest_files.o,$(RUNTIME_OBJECTS)) $(BUILD_DIR)/runtime-guest_files-crash.o src/runtime/winfile.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

.PHONY: check-fs4-hardlink-wal
check-fs4-hardlink-wal: $(BUILD_DIR)/nt-storage-handle-broker $(BUILD_DIR)/nt-storage-handle-broker-crash
	PYTHONDONTWRITEBYTECODE=1 PYTHONWARNINGS=error::ResourceWarning python3 -W error::ResourceWarning tests/fs4_hardlink_wal_test.py \
	    "$(BUILD_DIR)/nt-storage-handle-broker" "$(BUILD_DIR)/nt-storage-handle-broker-crash"

check: check-fs4-hardlink-wal

# Real PE32+ fixture imports kernel32!CreateHardLinkW. This is independent
# from the native C differential probe and never executes an unknown PE.
$(BUILD_DIR)/fs4-hardlink-fixture.exe: tests/pe/fs4_hardlink_fixture.c | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" -lkernel32

.PHONY: check-pe-fs4-hardlink
check-pe-fs4-hardlink: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/fs4-hardlink-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/fs4-hardlink-fixture.exe

check: check-pe-fs4-hardlink

.PHONY: check-fs4-service-supervisor
check-fs4-service-supervisor:
	PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests -p 'test_fs_service_supervisor.py'

check: check-fs4-service-supervisor

$(BUILD_DIR)/fs4-ntfs-probe: src/tools/fs4_ntfs_probe.c $(RUNTIME_OBJECTS) src/runtime/winfile.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

.PHONY: check-fs4-ntfs-diff
check-fs4-ntfs-diff: $(BUILD_DIR)/fs4-ntfs-probe
	PYTHONDONTWRITEBYTECODE=1 python3 tests/fs4_ntfs_probe_smoke.py "$(BUILD_DIR)/fs4-ntfs-probe"
	PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests -p 'test_fs4_ntfs_diff.py'

check: check-fs4-ntfs-diff

# Native NT ACL descriptor engine: no POSIX chmod reinterpretation.
$(BUILD_DIR)/nt-acl-engine-test: tests/nt_acl_engine_test.c src/runtime/nt_acl_engine.c src/runtime/nt_acl_engine.h src/runtime/nt_uidm.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) \
	    tests/nt_acl_engine_test.c src/runtime/nt_acl_engine.c -o "$@"

.PHONY: check-nt-acl-engine
check-nt-acl-engine: $(BUILD_DIR)/nt-acl-engine-test
	"$(BUILD_DIR)/nt-acl-engine-test"

check: check-nt-acl-engine

# M7.5: canonical mutant transitions + ACL admission foundation.
$(BUILD_DIR)/nt-mutant-state-test: tests/nt_mutant_state_test.c src/runtime/nt_mutant_state.h src/runtime/nt_mutant_acl.h src/runtime/nt_acl_engine.c src/runtime/nt_acl_engine.h src/runtime/nt_uidm.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) tests/nt_mutant_state_test.c src/runtime/nt_acl_engine.c -o "$@"
.PHONY: check-nt-mutant-state
check-nt-mutant-state: $(BUILD_DIR)/nt-mutant-state-test
	"$(BUILD_DIR)/nt-mutant-state-test"
$(BUILD_DIR)/runtime-threads.o: src/runtime/nt_mutant_state.h src/runtime/nt_mutant_acl.h src/runtime/nt_acl_engine.h
check: check-nt-mutant-state

# M7.4: common UID/SID mapping and namespace coordinate regression.
$(BUILD_DIR)/nt-uidm-test: tests/nt_uidm_test.c src/runtime/nt_acl_engine.c src/runtime/nt_acl_engine.h src/runtime/nt_uidm.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) tests/nt_uidm_test.c src/runtime/nt_acl_engine.c -o "$@"

.PHONY: check-nt-uidm
check-nt-uidm: $(BUILD_DIR)/nt-uidm-test
	"$(BUILD_DIR)/nt-uidm-test"

check: check-nt-uidm

# Trusted-only SD persistence using a pinned inode, not an ACL setter for PE.
$(BUILD_DIR)/nt-acl-storage-test: tests/nt_acl_storage_test.c src/runtime/nt_acl_storage.c src/runtime/nt_acl_engine.c src/runtime/nt_acl_storage.h src/runtime/nt_acl_engine.h src/runtime/nt_uidm.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) \
	    tests/nt_acl_storage_test.c src/runtime/nt_acl_storage.c src/runtime/nt_acl_engine.c -o "$@"

.PHONY: check-nt-acl-storage
check-nt-acl-storage: $(BUILD_DIR)/nt-acl-storage-test
	"$(BUILD_DIR)/nt-acl-storage-test"

check: check-nt-acl-storage

# Common, read-only ACL gate compiled into the service UID runtime.
$(BUILD_DIR)/nt-acl-policy-test: tests/nt_acl_policy_test.c src/runtime/nt_acl_policy.c src/runtime/nt_acl_storage.c src/runtime/nt_acl_engine.c src/runtime/nt_acl_policy.h src/runtime/nt_acl_storage.h src/runtime/nt_acl_engine.h src/runtime/nt_uidm.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) \
	    tests/nt_acl_policy_test.c src/runtime/nt_acl_policy.c src/runtime/nt_acl_storage.c src/runtime/nt_acl_engine.c -o "$@"

.PHONY: check-nt-acl-policy
check-nt-acl-policy: $(BUILD_DIR)/nt-acl-policy-test
	"$(BUILD_DIR)/nt-acl-policy-test"

check: check-nt-acl-policy

.PHONY: check-fs4-acl-enforcement
check-fs4-acl-enforcement: $(BUILD_DIR)/nt-storage-handle-broker
	PYTHONDONTWRITEBYTECODE=1 PYTHONWARNINGS=error::ResourceWarning python3 -W error::ResourceWarning \
	    tests/fs4_acl_enforcement_test.py "$(BUILD_DIR)/nt-storage-handle-broker"

check: check-fs4-acl-enforcement

.PHONY: check-fs4-acl-setter
check-fs4-acl-setter: $(BUILD_DIR)/nt-storage-handle-broker
	PYTHONDONTWRITEBYTECODE=1 PYTHONWARNINGS=error::ResourceWarning python3 -W error::ResourceWarning \
	    tests/fs4_acl_setter_test.py "$(BUILD_DIR)/nt-storage-handle-broker"
check: check-fs4-acl-setter

.PHONY: check-fs4-fuse-acl
check-fs4-fuse-acl: $(BUILD_DIR)/nt-dos83-fuse
	PYTHONDONTWRITEBYTECODE=1 PYTHONWARNINGS=error::ResourceWarning python3 -W error::ResourceWarning \
	    tests/fs4_fuse_acl_test.py "$(BUILD_DIR)/nt-dos83-fuse"

check: check-fs4-fuse-acl

.PHONY: check-fs4-reparse-wal
check-fs4-reparse-wal: $(BUILD_DIR)/nt-dos83-mediator
	PYTHONDONTWRITEBYTECODE=1 python3 tests/fs4_reparse_symlink_wal.py "$(BUILD_DIR)/nt-dos83-mediator"

check: check-fs4-reparse-wal

$(BUILD_DIR)/nt-dos83-mediator: src/tools/dos83_mediator.c $(RUNTIME_OBJECTS) src/runtime/compat.h src/runtime/winfile.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

check-dos83-mediator: $(BUILD_DIR)/nt-dos83-mediator
	sh tests/dos83_mediator_smoke.sh "$(BUILD_DIR)/nt-dos83-mediator"

.PHONY: check-dos83-wal
check-dos83-wal: $(BUILD_DIR)/nt-dos83-mediator $(BUILD_DIR)/nt-dos83-mediator-crash
	PYTHONDONTWRITEBYTECODE=1 python3 tests/dos83_wal_recovery.py "$(BUILD_DIR)/nt-dos83-mediator"
	PYTHONDONTWRITEBYTECODE=1 python3 tests/dos83_replacement_recovery.py "$(BUILD_DIR)/nt-dos83-mediator" "$(BUILD_DIR)/nt-dos83-mediator-crash"

check: check-dos83-wal

# Compile crash hooks ONLY into this standalone test mediator. Production
# runtime/PE objects do not receive the injection macro, nor a trigger
# controllable by an untrusted guest program.
$(BUILD_DIR)/runtime-guest_files-crash.o: src/runtime/guest_files.c src/runtime/dos83_alias.inc src/runtime/dos83_wal.inc src/runtime/compat.h src/runtime/winfile.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(ICU_CFLAGS) $(WARN_CFLAGS) $(CFLAGS) \
	    -DNTNATIVE_TEST_DOS83_CRASH_HOOKS -pthread -c "$<" -o "$@"

$(BUILD_DIR)/nt-dos83-mediator-crash: src/tools/dos83_mediator.c $(filter-out $(BUILD_DIR)/runtime-guest_files.o,$(RUNTIME_OBJECTS)) $(BUILD_DIR)/runtime-guest_files-crash.o src/runtime/winfile.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

.PHONY: check-dos83-sigkill
check-dos83-sigkill: $(BUILD_DIR)/nt-dos83-mediator $(BUILD_DIR)/nt-dos83-mediator-crash
	PYTHONDONTWRITEBYTECODE=1 python3 tests/dos83_wal_sigkill.py \
	    "$(BUILD_DIR)/nt-dos83-mediator" "$(BUILD_DIR)/nt-dos83-mediator-crash"

check: check-dos83-sigkill

.PHONY: check-dos83-alias-durability
check-dos83-alias-durability: $(BUILD_DIR)/nt-dos83-mediator $(BUILD_DIR)/nt-dos83-mediator-crash
	PYTHONDONTWRITEBYTECODE=1 python3 tests/dos83_alias_sigkill.py \
	    "$(BUILD_DIR)/nt-dos83-mediator" "$(BUILD_DIR)/nt-dos83-mediator-crash"

check: check-dos83-alias-durability

.PHONY: check-dos83-wal-io-failure
check-dos83-wal-io-failure: $(BUILD_DIR)/nt-dos83-mediator $(BUILD_DIR)/nt-dos83-mediator-crash
	PYTHONDONTWRITEBYTECODE=1 python3 tests/dos83_wal_io_failure.py \
	    "$(BUILD_DIR)/nt-dos83-mediator" "$(BUILD_DIR)/nt-dos83-mediator-crash"

check: check-dos83-wal-io-failure

.PHONY: check-dos83-pending-delete-durability
check-dos83-pending-delete-durability: $(BUILD_DIR)/nt-dos83-mediator $(BUILD_DIR)/nt-dos83-mediator-crash
	PYTHONDONTWRITEBYTECODE=1 python3 tests/dos83_pending_delete_sigkill.py \
	    "$(BUILD_DIR)/nt-dos83-mediator" "$(BUILD_DIR)/nt-dos83-mediator-crash"

check: check-dos83-pending-delete-durability

.PHONY: check-dos83-namespace-durability
check-dos83-namespace-durability: $(BUILD_DIR)/nt-dos83-mediator $(BUILD_DIR)/nt-dos83-mediator-crash
	PYTHONDONTWRITEBYTECODE=1 python3 tests/dos83_namespace_sigkill.py \
	    "$(BUILD_DIR)/nt-dos83-mediator" "$(BUILD_DIR)/nt-dos83-mediator-crash"

check: check-dos83-namespace-durability

.PHONY: check-dos83-pending-wal-admission
check-dos83-pending-wal-admission: $(BUILD_DIR)/nt-dos83-mediator
	PYTHONDONTWRITEBYTECODE=1 python3 tests/dos83_pending_wal_admission.py "$(BUILD_DIR)/nt-dos83-mediator"

check: check-dos83-pending-wal-admission

.PHONY: check-dos83-all-grants
check-dos83-all-grants: $(BUILD_DIR)/nt-dos83-mediator
	PYTHONDONTWRITEBYTECODE=1 python3 tests/dos83_wal_all_grants.py \
	    "$(BUILD_DIR)/nt-dos83-mediator"

check: check-dos83-all-grants

.PHONY: check-dos83-bad-source
check-dos83-bad-source: $(BUILD_DIR)/nt-dos83-mediator
	PYTHONDONTWRITEBYTECODE=1 python3 tests/dos83_wal_bad_source.py "$(BUILD_DIR)/nt-dos83-mediator"

check: check-dos83-bad-source

$(BUILD_DIR)/mines-services-test: tests/mines_services_test.c $(RUNTIME_OBJECTS) src/runtime/compat.h src/runtime/user_folders.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) -Wl,--wrap=fdatasync $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

$(BUILD_DIR)/desktop-test: tests/desktop_test.c $(RUNTIME_OBJECTS) src/runtime/desktop.h src/runtime/raw_input.h src/runtime/wheel_diagnostic.h tests/wheel_test_helpers.h tests/sdl_wheel_abi.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(DESKTOP_CFLAGS) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

$(BUILD_DIR)/dialog-test: tests/dialog_test.c $(RUNTIME_OBJECTS) src/runtime/dialogs.h \
    src/runtime/desktop_resources.h src/runtime/user_folders.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(DESKTOP_CFLAGS) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

$(BUILD_DIR)/runtime-desktop.o: src/runtime/wheel_diagnostic.h
$(BUILD_DIR)/wheel-diagnostic-test: tests/wheel_diagnostic_test.c $(RUNTIME_OBJECTS) src/runtime/wheel_diagnostic.h tests/wheel_test_helpers.h tests/sdl_wheel_abi.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(DESKTOP_CFLAGS) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"
$(BUILD_DIR)/sdl-wheel-abi-test: tests/sdl_wheel_abi_test.c tests/sdl_wheel_abi.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(DESKTOP_CFLAGS) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) tests/sdl_wheel_abi_test.c $(DESKTOP_LIBS) -ldl -o "$@"
.PHONY: check-sdl-wheel-abi check-wheel-diagnostics
check-sdl-wheel-abi: $(BUILD_DIR)/sdl-wheel-abi-test
	timeout 30s $(BUILD_DIR)/sdl-wheel-abi-test

check-wheel-diagnostics: $(BUILD_DIR)/wheel-diagnostic-test $(BUILD_DIR)/sdl-wheel-abi-test
	bash scripts/run-nt-sdl25-desktop.sh "$(BUILD_DIR)" --diagnostics-only

check-desktop: $(BUILD_DIR)/desktop-test $(BUILD_DIR)/dialog-test $(BUILD_DIR)/pe-desktop-host $(BUILD_DIR)/wheel-diagnostic-test $(BUILD_DIR)/sdl-wheel-abi-test
	bash scripts/run-nt-sdl25-desktop.sh "$(BUILD_DIR)"


$(BUILD_DIR)/import-scan-test: tests/pe/import_scan_test.c src/pe/imports.c \
    src/pe/imports.h src/pe/pe_bytes.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(PE_INCLUDES) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c,$^) $(LDLIBS) -o "$@"

check: $(BUILD_DIR)/counter-test $(BUILD_DIR)/nt-native-probe $(BUILD_DIR)/runtime-test $(BUILD_DIR)/process-thread-test $(BUILD_DIR)/thread-affinity-test $(BUILD_DIR)/thread-group-affinity-test $(BUILD_DIR)/process-priority-class-test $(BUILD_DIR)/dynamic-priority-boost-test $(BUILD_DIR)/process-priority-multithread-test $(BUILD_DIR)/priority-boost-boundary-test $(BUILD_DIR)/process-affinity-mask-test $(BUILD_DIR)/process-group-inheritance-test $(BUILD_DIR)/process-group-synthetic-80cpu-test $(BUILD_DIR)/external-thread-boundary-test $(BUILD_DIR)/thread-broker-auth-test $(BUILD_DIR)/thread-broker-registry-test $(BUILD_DIR)/thread-broker-ipc-test $(BUILD_DIR)/supervisor-authenticated-ipc-test $(BUILD_DIR)/broker-transport-failure-test $(BUILD_DIR)/supervisor-control-ipc-test $(BUILD_DIR)/supervisor-context-rollback-ok-test $(BUILD_DIR)/supervisor-context-rollback-fatal-test $(BUILD_DIR)/supervisor-fp-rollback-ok-test $(BUILD_DIR)/supervisor-fp-rollback-fatal-test $(BUILD_DIR)/supervisor-mixed-rollback-ok-test $(BUILD_DIR)/supervisor-mixed-rollback-fatal-test $(BUILD_DIR)/supervisor-rax-rollback-ok-test $(BUILD_DIR)/supervisor-rax-rollback-fatal-test $(BUILD_DIR)/runtime-supervisor-win32-test $(BUILD_DIR)/runtime-supervisor-launch-test $(BUILD_DIR)/guest-boundary-import-test $(BUILD_DIR)/guest-boundary-cet-test $(BUILD_DIR)/inherited-file-test \
       $(BUILD_DIR)/compat-batch-test $(BUILD_DIR)/section-memory-test $(BUILD_DIR)/nt-object-broker $(BUILD_DIR)/object-broker-test $(BUILD_DIR)/mines-services-test $(BUILD_DIR)/import-scan-test \
       $(BUILD_DIR)/guest-thread-test $(BUILD_DIR)/guest-profile-test $(BUILD_DIR)/native-audio-test \
       $(BUILD_DIR)/console-test $(BUILD_DIR)/vulkan-probe-test $(BUILD_DIR)/vk-mock/libvulkan.so.1 $(BUILD_DIR)/nt-dos83-mediator
	$(BUILD_DIR)/counter-test
	$(BUILD_DIR)/nt-native-probe
	$(BUILD_DIR)/runtime-test
	timeout 20s $(BUILD_DIR)/process-thread-test
	timeout 20s $(BUILD_DIR)/thread-affinity-test
	timeout 20s $(BUILD_DIR)/thread-group-affinity-test
	timeout 20s $(BUILD_DIR)/process-priority-class-test
	NT_NATIVE_EXPERIMENTAL_BOOST=1 timeout 20s $(BUILD_DIR)/dynamic-priority-boost-test
	timeout 20s $(BUILD_DIR)/process-priority-multithread-test
	timeout 20s $(BUILD_DIR)/priority-boost-boundary-test
	timeout 20s $(BUILD_DIR)/process-affinity-mask-test
	timeout 20s $(BUILD_DIR)/process-group-inheritance-test
	timeout 20s $(BUILD_DIR)/process-group-synthetic-80cpu-test
	timeout 20s $(BUILD_DIR)/external-thread-boundary-test
	timeout 20s $(BUILD_DIR)/thread-broker-auth-test
	timeout 20s $(BUILD_DIR)/thread-broker-registry-test
	timeout 20s $(BUILD_DIR)/thread-broker-ipc-test
	timeout 25s $(BUILD_DIR)/supervisor-authenticated-ipc-test
	timeout 35s $(BUILD_DIR)/broker-transport-failure-test
	timeout 35s $(BUILD_DIR)/supervisor-control-ipc-test
	timeout 20s $(BUILD_DIR)/supervisor-context-rollback-ok-test
	timeout 20s $(BUILD_DIR)/supervisor-context-rollback-fatal-test
	timeout 20s $(BUILD_DIR)/supervisor-fp-rollback-ok-test
	timeout 20s $(BUILD_DIR)/supervisor-fp-rollback-fatal-test
	timeout 20s $(BUILD_DIR)/supervisor-mixed-rollback-ok-test
	timeout 20s $(BUILD_DIR)/supervisor-mixed-rollback-fatal-test
	timeout 20s $(BUILD_DIR)/supervisor-rax-rollback-ok-test
	timeout 20s $(BUILD_DIR)/supervisor-rax-rollback-fatal-test
	timeout 25s $(BUILD_DIR)/runtime-supervisor-launch-test
	timeout 30s $(BUILD_DIR)/runtime-supervisor-win32-test
	timeout 20s $(BUILD_DIR)/guest-boundary-import-test
	timeout 10s $(BUILD_DIR)/guest-boundary-cet-test
	timeout 20s $(BUILD_DIR)/inherited-file-test
	timeout 30s $(BUILD_DIR)/compat-batch-test
	timeout 30s $(BUILD_DIR)/section-memory-test
	sh tests/object_broker_smoke.sh "$(BUILD_DIR)/nt-object-broker" "$(BUILD_DIR)/object-broker-test"
	sh tests/dos83_mediator_smoke.sh "$(BUILD_DIR)/nt-dos83-mediator"
	timeout 30s $(BUILD_DIR)/mines-services-test
	$(BUILD_DIR)/import-scan-test
	$(BUILD_DIR)/guest-thread-test
	$(BUILD_DIR)/guest-profile-test
	$(BUILD_DIR)/native-audio-test
	timeout 20s $(BUILD_DIR)/console-test
	$(BUILD_DIR)/vulkan-probe-test

	NT_VULKAN_MOCK_CASE=ready NT_VULKAN_EXPECT_STATE=6 LD_LIBRARY_PATH="$(abspath $(BUILD_DIR)/vk-mock)" $(BUILD_DIR)/vulkan-probe-test
	NT_VULKAN_MOCK_CASE=old NT_VULKAN_EXPECT_STATE=5 LD_LIBRARY_PATH="$(abspath $(BUILD_DIR)/vk-mock)" $(BUILD_DIR)/vulkan-probe-test
	NT_VULKAN_MOCK_CASE=noswap NT_VULKAN_EXPECT_STATE=4 LD_LIBRARY_PATH="$(abspath $(BUILD_DIR)/vk-mock)" $(BUILD_DIR)/vulkan-probe-test
	NT_VULKAN_MOCK_CASE=empty NT_VULKAN_EXPECT_STATE=3 LD_LIBRARY_PATH="$(abspath $(BUILD_DIR)/vk-mock)" $(BUILD_DIR)/vulkan-probe-test

# These explicit flags keep the fixture freestanding, position independent
# within .text, and free of host sanitizer and library dependencies.
$(BUILD_DIR)/fixture.elf.o: tests/pe/fixture.c tests/pe/fixture_abi.h include/ntnative/counter.h include/ntnative/runtime.h | $(BUILD_DIR)
	$(CC) $(INCLUDES) $(WARN_CFLAGS) -O2 -ffreestanding -fno-pie \
	    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
	    -fno-toplevel-reorder -fno-reorder-blocks-and-partition -c $< -o "$@"

$(BUILD_DIR)/fixture.coff.o: $(BUILD_DIR)/fixture.elf.o
	$(OBJCOPY) -j .text -O pe-x86-64 "$<" "$@"

OBJCOPY ?= objcopy
OBJDUMP ?= objdump

$(BUILD_DIR)/nt-counter.exe: $(BUILD_DIR)/fixture.coff.o tests/pe/fixture.ld
	$(LD) -m i386pep -T tests/pe/fixture.ld --entry fixture_entry --subsystem console \
	    --no-insert-timestamp --disable-reloc-section --strip-all -o "$@" "$<"

$(BUILD_DIR)/fixture-embedded.o: tests/pe/embed.S $(BUILD_DIR)/nt-counter.exe
	$(CC) -DNT_PE_FIXTURE_PATH='"$(BUILD_DIR)/nt-counter.exe"' -c "$<" -o "$@"

$(BUILD_DIR)/pe-host: tests/pe/host.c $(BUILD_DIR)/fixture-embedded.o $(BUILD_DIR)/counter.o \
    tests/pe/fixture_abi.h src/pe/pe_bytes.h include/ntnative/runtime.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(PE_INCLUDES) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) -o "$@"

check-pe: $(BUILD_DIR)/pe-host
	$(OBJDUMP) -f $(BUILD_DIR)/nt-counter.exe
	$(BUILD_DIR)/pe-host

$(BUILD_DIR)/pe-image-test: tests/pe/image_test.c src/pe/image.c $(PE_IMAGE_HEADERS) include/ntnative/runtime.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(PE_INCLUDES) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    tests/pe/image_test.c src/pe/image.c $(LDLIBS) -o "$@"

check-pe-image: $(BUILD_DIR)/pe-image-test
	$(BUILD_DIR)/pe-image-test

# Real Windows PE32+ integration for the opt-in authenticated supervisor.
# This does NOT enable ptrace control in the normal PE launcher.
$(BUILD_DIR)/async-supervisor-fixture.exe: tests/pe/async_supervisor_fixture.c $(BUILD_DIR)/guest_companion.dll | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) -fno-builtin \
	    -fno-tree-loop-distribute-patterns $(PE_FIXTURE_LDFLAGS) \
	    -o "$@" "$<" $(BUILD_DIR)/fixture-guest_companion.a -lntdll -lkernel32 -lgcc
	# libgcc provides the real x64 __chkstk_ms stack-guard probing helper
	# for the large Windows CONTEXT locals. Do not replace it with a stub.

$(BUILD_DIR)/pe-async-supervisor-host: tests/pe/async_supervisor_host.c src/pe/image.c src/pe/dll_graph.c $(RUNTIME_OBJECTS) \
    $(PE_IMAGE_HEADERS) src/pe/dll_graph.h src/runtime/compat.h src/runtime/sync.h include/ntnative/guest_boundary_runtime.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(PE_INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    tests/pe/async_supervisor_host.c src/pe/image.c src/pe/dll_graph.c $(RUNTIME_OBJECTS) \
	    $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

.PHONY: check-pe-async-supervisor
check-pe-async-supervisor: $(BUILD_DIR)/pe-async-supervisor-host $(BUILD_DIR)/async-supervisor-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 30s \
	    $(BUILD_DIR)/pe-async-supervisor-host $(BUILD_DIR)/async-supervisor-fixture.exe

$(BUILD_DIR)/pe-external-host: tests/pe/external_host.c src/pe/image.c src/pe/dll_graph.c $(RUNTIME_OBJECTS) \
    $(PE_IMAGE_HEADERS) src/pe/dll_graph.h src/runtime/winbase.h src/runtime/sync.h include/ntnative/guest_thread.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(PE_INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    tests/pe/external_host.c src/pe/image.c src/pe/dll_graph.c $(RUNTIME_OBJECTS) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

check-pe-external: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/win32-desktop.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/win32-desktop.exe

$(BUILD_DIR)/console-fixture.exe: tests/pe/console_fixture.c | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) \
	    $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" -lkernel32

check-pe-console: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/console-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 25s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/console-fixture.exe

# GCC 16 emits an out-of-line memset for aggregate initialization
# even with -ffreestanding. No Windows CRT may be linked into fixtures.
# The implementation itself is compiled without loop-to-memset lowering.
# Exercise the local freestanding symbol on the Linux host as well as
# linking it into real PE32+ fixtures: redzones and zero-byte behavior.
$(BUILD_DIR)/fixture-memory-test: tests/fixture_memory_test.c tests/pe/fixture_memory.c | $(BUILD_DIR)
	$(CC) $(WARN_CFLAGS) $(CFLAGS) -fno-builtin \
	    -fno-tree-loop-distribute-patterns $^ -o "$@"

.PHONY: check-fixture-memory
check-fixture-memory: $(BUILD_DIR)/fixture-memory-test
	timeout 10s $(BUILD_DIR)/fixture-memory-test

$(BUILD_DIR)/fixture-memory.o: tests/pe/fixture_memory.c | $(BUILD_DIR)
	$(MINGW_CC) -std=c17 -Wall -Wextra -Wpedantic -Werror -O2 \
	    -ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns \
	    -fno-stack-protector -c "$<" -o "$@"

$(BUILD_DIR)/displayconfig-fixture.exe: tests/pe/displayconfig_fixture.c $(BUILD_DIR)/fixture-memory.o | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) \
	    $(PE_FIXTURE_LDFLAGS) -o "$@" $^ -luser32

check-pe-displayconfig: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/displayconfig-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 25s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/displayconfig-fixture.exe

ifneq ($(strip $(VKD3D_LIBS)),)
$(BUILD_DIR)/fixture-streamline-graphics.a: tests/pe/streamline-graphics.def | $(BUILD_DIR)
	$(MINGW_DLLTOOL) -d "$<" -l "$@"

$(BUILD_DIR)/graphics-fixture.exe: tests/pe/graphics_fixture.c $(BUILD_DIR)/fixture-streamline-graphics.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" $^ -lkernel32 -luser32 -lgdi32

$(BUILD_DIR)/fixture-vulkan-guest.a: tests/pe/vulkan_guest.def | $(BUILD_DIR)
	$(MINGW_DLLTOOL) -d "$<" -l "$@"

# Only Vulkan SDK headers, never Linux libc headers in a Win64 build.
$(BUILD_DIR)/vulkan-pe-headers/.ready: | $(BUILD_DIR)
	mkdir -p "$(BUILD_DIR)/vulkan-pe-headers"
	cp -R "$(shell $(PKG_CONFIG) --variable=includedir vulkan)/vulkan" "$(BUILD_DIR)/vulkan-pe-headers/"
	if test -d "$(shell $(PKG_CONFIG) --variable=includedir vulkan)/vk_video"; then cp -R "$(shell $(PKG_CONFIG) --variable=includedir vulkan)/vk_video" "$(BUILD_DIR)/vulkan-pe-headers/"; fi
	touch "$@"
$(BUILD_DIR)/vulkan-guest-fixture.exe: tests/pe/vulkan_guest_fixture.c $(BUILD_DIR)/fixture-vulkan-guest.a | $(BUILD_DIR)/vulkan-pe-headers/.ready
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -isystem "$(BUILD_DIR)/vulkan-pe-headers/vulkan" -isystem "$(BUILD_DIR)/vulkan-pe-headers" -o "$@" $^ -lkernel32 -lgcc

GLSLANG_VALIDATOR ?= glslangValidator
$(BUILD_DIR)/vulkan_compute_spv.h: tests/pe/vulkan_compute.comp | $(BUILD_DIR)
	$(GLSLANG_VALIDATOR) -V --target-env vulkan1.0 --vn nt_compute_spv -o "$@" "$<"
$(BUILD_DIR)/vulkan-compute-fixture.exe: tests/pe/vulkan_compute_fixture.c $(BUILD_DIR)/fixture-vulkan-guest.a $(BUILD_DIR)/vulkan_compute_spv.h | $(BUILD_DIR)/vulkan-pe-headers/.ready
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -I"$(BUILD_DIR)" -isystem "$(BUILD_DIR)/vulkan-pe-headers/vulkan" -isystem "$(BUILD_DIR)/vulkan-pe-headers" -o "$@" $(filter-out %.h,$^) -lkernel32 -lgcc
.PHONY: check-pe-vulkan-compute
check-pe-vulkan-compute: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/vulkan-compute-fixture.exe
	SDL_VIDEODRIVER=offscreen timeout 45s $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/vulkan-compute-fixture.exe

$(BUILD_DIR)/vulkan-wsi-fixture.exe: tests/pe/vulkan_wsi_fixture.c $(BUILD_DIR)/fixture-vulkan-guest.a | $(BUILD_DIR)/vulkan-pe-headers/.ready
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -isystem "$(BUILD_DIR)/vulkan-pe-headers/vulkan" -isystem "$(BUILD_DIR)/vulkan-pe-headers" -o "$@" $^ -luser32 -lkernel32 -lgcc
.PHONY: check-pe-vulkan-wsi
check-pe-vulkan-wsi: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/vulkan-wsi-fixture.exe
	NT_VULKAN_EXPERIMENTAL_SWAPCHAIN=1 timeout 45s $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/vulkan-wsi-fixture.exe

$(BUILD_DIR)/graphics-direct-policy-fixture.exe: tests/pe/graphics_fixture.c $(BUILD_DIR)/fixture-streamline-graphics.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -DNT_EXPECT_DIRECT_REFUSAL -o "$@" $^ -lkernel32 -luser32 -lgdi32

$(BUILD_DIR)/graphics-direct-wsi-fixture.exe: tests/pe/graphics_fixture.c $(BUILD_DIR)/fixture-streamline-graphics.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -DNT_EXPECT_DIRECT_WSI -o "$@" $^ -lkernel32 -luser32 -lgdi32

$(BUILD_DIR)/graphics-benchmark-fixture.exe: tests/pe/graphics_fixture.c $(BUILD_DIR)/fixture-streamline-graphics.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -DNT_GRAPHICS_BENCHMARK -o "$@" $^ -lkernel32 -luser32 -lgdi32

.PHONY: check-pe-graphics-direct
check-pe-graphics-direct: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/graphics-direct-wsi-fixture.exe
	NT_HOST_PRESENT_MODE=direct timeout 45s $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/graphics-direct-wsi-fixture.exe

check-pe-graphics: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/graphics-fixture.exe $(BUILD_DIR)/graphics-direct-policy-fixture.exe $(BUILD_DIR)/vulkan-guest-fixture.exe
	NT_HOST_PRESENT_MODE=direct SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 30s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/graphics-direct-policy-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 30s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/vulkan-guest-fixture.exe
	NT_HOST_PRESENT_MODE=diagnostic-readback SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 30s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/graphics-fixture.exe

$(BUILD_DIR)/fixture-dxcompiler.a: tests/pe/dxcompiler.def | $(BUILD_DIR)
	$(MINGW_DLLTOOL) -d "$<" -l "$@"

$(BUILD_DIR)/shader-fixture.exe: tests/pe/shader_fixture.c $(BUILD_DIR)/fixture-dxcompiler.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" $^ -ld3dcompiler_47 -lkernel32

check-pe-shaders: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/shader-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 30s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/shader-fixture.exe
$(BUILD_DIR)/graphics-import-names-test: tests/pe/graphics_import_names_test.c src/pe/imports.c src/pe/imports.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) -Isrc/pe $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    tests/pe/graphics_import_names_test.c src/pe/imports.c -o "$@"

.PHONY: check-pe-graphics-import-names
check-pe-graphics-import-names: $(BUILD_DIR)/graphics-import-names-test $(BUILD_DIR)/graphics-fixture.exe $(BUILD_DIR)/shader-fixture.exe
	timeout 10s $(BUILD_DIR)/graphics-import-names-test $(BUILD_DIR)/graphics-fixture.exe $(BUILD_DIR)/shader-fixture.exe

else
check-pe-graphics check-pe-graphics-direct check-pe-vulkan-wsi check-pe-vulkan-compute check-pe-shaders check-pe-graphics-import-names:
	@echo 'This check requires libvkd3d, libvkd3d-utils and Vulkan development files.' >&2
	@exit 1
endif

ifneq ($(strip $(IMAGE_LIBS)),)
$(BUILD_DIR)/wic-fixture.exe: tests/pe/wic_fixture.c | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" $< -lole32 -lkernel32

check-pe-wic: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/wic-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/wic-fixture.exe
else
check-pe-wic:
	@echo 'check-pe-wic requires SDL2_image development files.' >&2
	@exit 1
endif

check-pe-native: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/native-services.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 25s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/native-services.exe

$(BUILD_DIR)/fixture-kernel_sync.a $(BUILD_DIR)/fixture-kernel_base.a \
    $(BUILD_DIR)/fixture-user_rect.a $(BUILD_DIR)/fixture-user_native.a: $(BUILD_DIR)/fixture-%.a: tests/pe/%.def | $(BUILD_DIR)
	$(MINGW_DLLTOOL) -d "$<" -l "$@"

$(BUILD_DIR)/fixture-nt_file_io.a: tests/pe/nt_file_io.def | $(BUILD_DIR)
	$(MINGW_DLLTOOL) -d "$<" -l "$@"

$(BUILD_DIR)/nt-file-io-fixture.exe: tests/pe/nt_file_io_fixture.c $(BUILD_DIR)/fixture-nt_file_io.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" $(BUILD_DIR)/fixture-nt_file_io.a -lkernel32

check-pe-nt-io: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/nt-file-io-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/nt-file-io-fixture.exe

$(BUILD_DIR)/kernel-services.exe: tests/pe/kernel_services_fixture.c $(BUILD_DIR)/fixture-kernel_sync.a $(BUILD_DIR)/fixture-kernel_base.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" $^ -lntdll -lkernel32

$(BUILD_DIR)/user-services.exe: tests/pe/user_services_fixture.c $(BUILD_DIR)/fixture-user_rect.a $(BUILD_DIR)/fixture-user_native.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" $^ -luser32 -lkernel32

check-pe-kernel-user: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/kernel-services.exe $(BUILD_DIR)/user-services.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/kernel-services.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/user-services.exe

$(BUILD_DIR)/teb-tls-fixture.exe: tests/pe/teb_tls_fixture.c | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" -lkernel32

check-pe-teb-tls: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/teb-tls-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/teb-tls-fixture.exe

$(BUILD_DIR)/fixture-nt_core.a: tests/pe/nt_core.def | $(BUILD_DIR)
	$(MINGW_DLLTOOL) -d "$<" -l "$@"

$(BUILD_DIR)/fixture-nt_apc.a: tests/pe/nt_apc.def | $(BUILD_DIR)
	$(MINGW_DLLTOOL) -d "$<" -l "$@"

$(BUILD_DIR)/apc-fixture.exe: tests/pe/apc_fixture.c $(BUILD_DIR)/fixture-nt_apc.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" $(BUILD_DIR)/fixture-nt_apc.a -lkernel32

# NTNATIVE project-specific cancellation extension: unlike Win32 APC
# queueing, it returns a ticket that can revoke only a not-yet-dequeued
# special APC. The test uses a real blocked PE worker and a read-only
# THREAD HANDLE, not a synthetic queue or host pointer.
$(BUILD_DIR)/cancel-special-apc-fixture.exe: tests/pe/cancel_special_apc_fixture.c $(BUILD_DIR)/fixture-nt_apc.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" $(BUILD_DIR)/fixture-nt_apc.a -lkernel32

.PHONY: check-pe-cancel-special-apc
check-pe-cancel-special-apc: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/cancel-special-apc-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/cancel-special-apc-fixture.exe

# Cooperative cancellation can be requested after a callback begins;
# the PE callback checks the request at a safe Win32 import boundary,
# returns normally, and the runtime records a terminal outcome.
$(BUILD_DIR)/special-apc-lifecycle-fixture.exe: tests/pe/special_apc_lifecycle_fixture.c $(BUILD_DIR)/fixture-nt_apc.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" $(BUILD_DIR)/fixture-nt_apc.a -lkernel32

.PHONY: check-pe-special-apc-lifecycle
check-pe-special-apc-lifecycle: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/special-apc-lifecycle-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/special-apc-lifecycle-fixture.exe

# Parent-owned START/DONE/ABORT ledger: synthetic replay tests run
# independently of the PE callback and without any ptrace privileges.
$(BUILD_DIR)/apc-parent-ledger-test: tests/apc_parent_ledger_test.c src/runtime/apc_parent_ledger.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) tests/apc_parent_ledger_test.c -o "$@"

.PHONY: check-apc-parent-ledger
check-apc-parent-ledger: $(BUILD_DIR)/apc-parent-ledger-test
	timeout 10s $(BUILD_DIR)/apc-parent-ledger-test

check: check-apc-parent-ledger

# A genuine PE busy loop contains no import, wait or yield in the
# interval between entering the loop and handling a remote special APC.
# Its kernel signal path is independent of the import-return checkpoint.
$(BUILD_DIR)/async-special-apc-loop-fixture.exe: tests/pe/async_special_apc_loop_fixture.c | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" -lkernel32

.PHONY: check-pe-async-special-apc
check-pe-async-special-apc: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/async-special-apc-loop-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/async-special-apc-loop-fixture.exe

# The same import-free Win64 thread executes RaiseException inside the
# asynchronously delivered APC and must recover through .pdata SEH.
$(BUILD_DIR)/async-special-apc-seh-fixture.exe: tests/pe/async_special_apc_loop_fixture.c tests/pe/async_special_apc_seh_callback.S $(BUILD_DIR)/fixture-seh.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -DNT_TEST_ASYNC_SEH -o "$@" "$<" tests/pe/async_special_apc_seh_callback.S $(BUILD_DIR)/fixture-seh.a -lkernel32

.PHONY: check-pe-async-special-apc-seh
check-pe-async-special-apc-seh: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/async-special-apc-seh-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/async-special-apc-seh-fixture.exe

check-pe-apc: check-pe-special-apc-lifecycle check-pe-cancel-special-apc $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/apc-fixture.exe $(BUILD_DIR)/special-apc-seh-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/apc-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/special-apc-seh-fixture.exe
	$(MAKE) BUILD_DIR=$(BUILD_DIR) check-pe-async-special-apc
	$(MAKE) BUILD_DIR=$(BUILD_DIR) check-pe-async-special-apc-seh

# APC callback with a genuine PE .pdata/.xdata frame-based SEH scope.
# No Linux signal handler, compiler builtin or host C SEH surrogate.
$(BUILD_DIR)/special-apc-seh-fixture.exe: tests/pe/special_apc_seh_fixture.S $(BUILD_DIR)/fixture-nt_apc.a $(BUILD_DIR)/fixture-seh.a | $(BUILD_DIR)
	$(MINGW_CC) -nostdlib $(PE_FIXTURE_LDFLAGS) -o "$@" $^ -lkernel32

$(BUILD_DIR)/guest_companion.dll: tests/pe/guest_companion_dll.c | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) -shared -nostdlib \
	    -Wl,--entry,DllMain,--subsystem,windows,--out-implib,$(BUILD_DIR)/fixture-guest_companion.a \
	    -o "$@" "$<" -lkernel32

$(BUILD_DIR)/guest_tls.dll: tests/pe/guest_tls_dll.c | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) -shared -nostdlib \
	    -Wl,--entry,DllMain,--subsystem,windows,--out-implib,$(BUILD_DIR)/fixture-guest_tls.a \
	    -o "$@" "$<" -lkernel32

$(BUILD_DIR)/guest-tls-fixture.exe: tests/pe/guest_tls_fixture.c $(BUILD_DIR)/guest_tls.dll | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" \
	    $(BUILD_DIR)/fixture-guest_tls.a -lkernel32

$(BUILD_DIR)/guest-loader-dynamic.exe: tests/pe/guest_loader_dynamic_fixture.c $(BUILD_DIR)/guest_companion.dll | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" -lkernel32

$(BUILD_DIR)/guest-loader-static.exe: tests/pe/guest_loader_static_fixture.c $(BUILD_DIR)/guest_companion.dll | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" $(BUILD_DIR)/fixture-guest_companion.a -lkernel32

check-pe-dll-graph: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/guest-loader-dynamic.exe $(BUILD_DIR)/guest-loader-static.exe $(BUILD_DIR)/guest-tls-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/guest-loader-dynamic.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/guest-loader-static.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/guest-tls-fixture.exe

$(BUILD_DIR)/core-objects-fixture.exe: tests/pe/core_objects_fixture.c $(BUILD_DIR)/fixture-nt_core.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" $(BUILD_DIR)/fixture-nt_core.a -lkernel32

check-pe-core-objects: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/core-objects-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/core-objects-fixture.exe

$(BUILD_DIR)/suspended-thread-fixture.exe: tests/pe/suspended_thread_fixture.c $(BUILD_DIR)/fixture-nt_core.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" $(BUILD_DIR)/fixture-nt_core.a -lkernel32

check-pe-suspended-thread: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/suspended-thread-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/suspended-thread-fixture.exe

$(BUILD_DIR)/thread-group-affinity-fixture.exe: tests/pe/thread_group_affinity_fixture.c | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" -lkernel32

check-pe-thread-groups: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/thread-group-affinity-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/thread-group-affinity-fixture.exe

$(BUILD_DIR)/priority-class-fixture.exe: tests/pe/priority_class_fixture.c $(BUILD_DIR)/fixture-nt_core.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" $(BUILD_DIR)/fixture-nt_core.a -lkernel32

check-pe-priority-class: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/priority-class-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/priority-class-fixture.exe

$(BUILD_DIR)/priority-boost-boundary-fixture.exe: tests/pe/priority_boost_boundary_fixture.c | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" -lkernel32

check-pe-priority-boost: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/priority-boost-boundary-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/priority-boost-boundary-fixture.exe

$(BUILD_DIR)/process-affinity-mask-fixture.exe: tests/pe/process_affinity_mask_fixture.c | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" -lkernel32

check-pe-process-affinity: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/process-affinity-mask-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/process-affinity-mask-fixture.exe

$(BUILD_DIR)/veh-fixture.exe: tests/pe/vectored_exception_fixture.S | $(BUILD_DIR)
	$(MINGW_CC) -nostdlib $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" -lkernel32

check-pe-veh: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/veh-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/veh-fixture.exe

$(BUILD_DIR)/named-event-fixture.exe: tests/pe/named_event_fixture.c $(BUILD_DIR)/fixture-nt_core.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" $(BUILD_DIR)/fixture-nt_core.a -lkernel32

check-pe-named-events: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/named-event-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/named-event-fixture.exe

$(BUILD_DIR)/nt-core-fixture.exe: tests/pe/nt_core_fixture.c $(BUILD_DIR)/fixture-nt_core.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" $(BUILD_DIR)/fixture-nt_core.a -lkernel32

check-pe-native-core: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/nt-core-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/nt-core-fixture.exe

$(BUILD_DIR)/virtual-memory-fixture.exe: tests/pe/virtual_memory_fixture.c | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" -lkernel32

check-pe-memory: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/virtual-memory-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/virtual-memory-fixture.exe

$(BUILD_DIR)/fixture-ws2_32.a: tests/pe/ws2_32.def | $(BUILD_DIR)
	$(MINGW_DLLTOOL) -d "$<" -l "$@"

$(BUILD_DIR)/native-services.exe: tests/pe/native_services_fixture.c $(BUILD_DIR)/fixture-ws2_32.a $(BUILD_DIR)/fixture-comctl32.a $(BUILD_DIR)/fixture-memory.o | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) \
	    $(PE_FIXTURE_LDFLAGS) -o "$@" $^ -lbcrypt -lshell32 -lole32 -luser32 -lgdi32 -lmsimg32 -ladvapi32 -limm32 -lkernel32

$(BUILD_DIR)/platform-fixture.exe: tests/pe/platform_fixture.c | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" $< -lshell32 -lole32 -loleaut32 -luser32 -lkernel32

check-pe-platform: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/platform-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/platform-fixture.exe

$(BUILD_DIR)/fixture-seh.a: tests/pe/seh.def | $(BUILD_DIR)
	$(MINGW_DLLTOOL) -d "$<" -l "$@"

$(BUILD_DIR)/seh-fixture.exe: tests/pe/seh_fixture.S $(BUILD_DIR)/fixture-seh.a | $(BUILD_DIR)
	$(MINGW_CC) -nostdlib $(PE_FIXTURE_LDFLAGS) -o "$@" $^ -lkernel32

$(BUILD_DIR)/hardware-seh-fixture.exe: tests/pe/hardware_seh_fixture.S $(BUILD_DIR)/fixture-seh.a | $(BUILD_DIR)
	$(MINGW_CC) -nostdlib $(PE_FIXTURE_LDFLAGS) -o "$@" $^ -lkernel32

.PHONY: check-pe-hardware-seh
check-pe-hardware-seh: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/hardware-seh-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/hardware-seh-fixture.exe

check-pe-seh: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/seh-fixture.exe $(BUILD_DIR)/hardware-seh-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/seh-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/hardware-seh-fixture.exe

$(BUILD_DIR)/child-parent-fixture.exe: tests/pe/child_process_fixture.c $(BUILD_DIR)/fixture-nt_core.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" $< $(BUILD_DIR)/fixture-nt_core.a -lkernel32

$(BUILD_DIR)/child-fixture.exe: tests/pe/child_process_fixture.c | $(BUILD_DIR)
	$(MINGW_CC) -DNT_CHILD_FIXTURE $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" $< -lkernel32

$(BUILD_DIR)/command-fixture.exe: tests/pe/command_fixture.c | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" $< -lshell32 -lkernel32

$(BUILD_DIR)/lstrcmp-fixture.exe: tests/pe/lstrcmp_fixture.c | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) \
	    -o "$@" "$<" -lkernel32

# Verify genuine MS x64 PE import resolution and execution on Linux.
check-pe-lstrcmp: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/pe-import-audit $(BUILD_DIR)/lstrcmp-fixture.exe
	$(BUILD_DIR)/pe-import-audit --verify $(BUILD_DIR)/lstrcmp-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/lstrcmp-fixture.exe

PE_ISOLATED_FIXTURES = $(BUILD_DIR)/win32-desktop.exe $(BUILD_DIR)/profile-fixture.exe \
    $(BUILD_DIR)/folder-fixture.exe $(BUILD_DIR)/child-parent-fixture.exe \
    $(BUILD_DIR)/child-fixture.exe $(BUILD_DIR)/command-fixture.exe

$(BUILD_DIR)/fixture-missing-import.a: tests/pe/missing_import_fixture.def | $(BUILD_DIR)
	$(MINGW_DLLTOOL) -d "$<" -l "$@"

$(BUILD_DIR)/missing-import-fixture.exe: tests/pe/missing_import_fixture.c $(BUILD_DIR)/fixture-missing-import.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) \
	    -o "$@" $^

# Preflight runs even on hosts where Bubblewrap cannot create namespaces.
# Direct imports are checked without executing untrusted PE code; this does
# not claim coverage of delay imports, LoadLibrary or dependent DLL semantics.
check-pe-preflight: $(BUILD_DIR)/pe-import-audit $(PE_ISOLATED_FIXTURES) $(BUILD_DIR)/lstrcmp-fixture.exe $(BUILD_DIR)/missing-import-fixture.exe
	$(BUILD_DIR)/pe-import-audit --verify $(PE_ISOLATED_FIXTURES) $(BUILD_DIR)/lstrcmp-fixture.exe
	@status=0; $(BUILD_DIR)/pe-import-audit --verify $(BUILD_DIR)/missing-import-fixture.exe \
	    > $(BUILD_DIR)/missing-import-audit.log 2>&1 || status=$$?; \
	    if [ "$$status" -ne 1 ] || \
	       ! grep -Eq 'unresolved[[:space:]]+KERNEL32[.]dll[[:space:]]+MissingNtNativeApi$$' $(BUILD_DIR)/missing-import-audit.log || \
	       ! grep -Eq '^1 direct imports, 0 with native equivalents, 1 unresolved' $(BUILD_DIR)/missing-import-audit.log; then \
	        cat $(BUILD_DIR)/missing-import-audit.log; \
	        echo "FAIL: auditor must return exactly 1 for the missing KERNEL32.dll!MissingNtNativeApi (not PE parse exit 2)" >&2; exit 1; \
	    fi; \
	    echo "PASS PE import preflight rejects a genuinely missing runtime API"

check-pe-isolated: check-pe-preflight $(BUILD_DIR)/pe-isolated-run
	sh tests/pe/run_external_fixture.sh $(BUILD_DIR)/pe-isolated-run $(BUILD_DIR)/win32-desktop.exe \
	    $(BUILD_DIR)/profile-fixture.exe $(BUILD_DIR)/folder-fixture.exe \
	    $(BUILD_DIR)/child-parent-fixture.exe $(BUILD_DIR)/child-fixture.exe $(BUILD_DIR)/command-fixture.exe

$(BUILD_DIR)/pe-isolated-run: src/tools/pe_isolated_run.c src/tools/guest_profile.c src/pe/image.c src/pe/dll_graph.c $(RUNTIME_OBJECTS) integration/nt-packages/packages/NT-Core/src/host_ioprio.c integration/nt-packages/include/nt_host_ioprio.h integration/nt-packages/packages/NT-Core/src/host_session.c integration/nt-packages/include/nt_host_session.h \
    $(PE_IMAGE_HEADERS) src/tools/guest_profile.h src/runtime/compat.h src/runtime/desktop.h src/runtime/desktop_resources.h \
    src/runtime/user_folders.h src/runtime/winbase.h src/runtime/winfile.h src/runtime/sync.h \
    src/runtime/child_process.h src/runtime/dxcompiler_path.h src/pe/dll_graph.h include/ntnative/guest_thread.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(PE_INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    -Iintegration/nt-packages/include src/tools/pe_isolated_run.c src/tools/guest_profile.c src/pe/image.c src/pe/dll_graph.c integration/nt-packages/packages/NT-Core/src/host_ioprio.c integration/nt-packages/packages/NT-Core/src/host_session.c $(RUNTIME_OBJECTS) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"


$(BUILD_DIR)/nt-counter-import.exe: tests/pe/import_fixture.c include/ntnative/counter.h | $(BUILD_DIR)
	$(MINGW_CC) $(INCLUDES) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) \
	    $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" -lntdll

$(BUILD_DIR)/win32-counter-import.exe: tests/pe/win32_counter_fixture.c | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) \
	    $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" -lkernel32

$(BUILD_DIR)/profile-fixture.exe: tests/pe/profile_fixture.c | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) \
	    $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" -lucrt

$(BUILD_DIR)/folder-fixture.exe: tests/pe/folder_fixture.c | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) \
	    $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" -lshell32 -lole32 -lucrt

$(BUILD_DIR)/fixture-comctl32.a: tests/pe/comctl32.def | $(BUILD_DIR)
	$(MINGW_DLLTOOL) -d "$<" -l "$@"

$(BUILD_DIR)/win32-desktop.exe: tests/pe/desktop_fixture.c $(BUILD_DIR)/fixture-comctl32.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) \
	    $(PE_FIXTURE_LDFLAGS) -o "$@" $^ -luser32 -lgdi32 -lcomdlg32

$(BUILD_DIR)/import-embedded.o: tests/pe/embed.S $(BUILD_DIR)/nt-counter-import.exe
	$(CC) -DNT_PE_FIXTURE_PATH='"$(BUILD_DIR)/nt-counter-import.exe"' -c "$<" -o "$@"

$(BUILD_DIR)/win32-import-embedded.o: tests/pe/embed.S $(BUILD_DIR)/win32-counter-import.exe
	$(CC) -DNT_PE_FIXTURE_PATH='"$(BUILD_DIR)/win32-counter-import.exe"' -c "$<" -o "$@"

$(BUILD_DIR)/desktop-embedded.o: tests/pe/embed.S $(BUILD_DIR)/win32-desktop.exe
	$(CC) -DNT_PE_FIXTURE_PATH='"$(BUILD_DIR)/win32-desktop.exe"' -c "$<" -o "$@"

$(BUILD_DIR)/pe-import-host: tests/pe/import_host.c src/pe/fixture_import.c \
    $(BUILD_DIR)/import-embedded.o $(RUNTIME_OBJECTS) $(PE_IMPORT_HEADERS) | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(PE_INCLUDES) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

$(BUILD_DIR)/pe-win32-import-host: tests/pe/import_host.c src/pe/fixture_import.c \
    $(BUILD_DIR)/win32-import-embedded.o $(RUNTIME_OBJECTS) $(PE_IMPORT_HEADERS) | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(PE_INCLUDES) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) -DTEST_WIN32_COUNTER \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

$(BUILD_DIR)/pe-desktop-host: tests/pe/import_host.c src/pe/fixture_import.c \
    $(BUILD_DIR)/desktop-embedded.o $(RUNTIME_OBJECTS) $(PE_IMPORT_HEADERS) src/runtime/desktop.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(PE_INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) -DTEST_DESKTOP \
	    $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

check-pe-import: $(BUILD_DIR)/pe-import-host $(BUILD_DIR)/pe-win32-import-host $(BUILD_DIR)/pe-import-audit
	$(OBJDUMP) -h -p $(BUILD_DIR)/nt-counter-import.exe $(BUILD_DIR)/win32-counter-import.exe
	$(BUILD_DIR)/pe-import-host
	$(BUILD_DIR)/pe-win32-import-host
	$(BUILD_DIR)/pe-import-audit $(BUILD_DIR)/nt-counter-import.exe
	$(BUILD_DIR)/pe-import-audit $(BUILD_DIR)/win32-counter-import.exe

$(BUILD_DIR)/counter-bench: tests/bench/counter_bench.c $(BUILD_DIR)/counter.o | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) $^ $(LDLIBS) -o "$@"

$(BUILD_DIR)/stage4-quantum-host: tests/bench/scheduler_quantum_observation.c | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(WARN_CFLAGS) $(CFLAGS) -std=c11 -pthread -o "$@" "$<"

.PHONY: check-stage4-quantum
check-stage4-quantum: $(BUILD_DIR)/stage4-quantum-host
	timeout 20s $(BUILD_DIR)/stage4-quantum-host > $(BUILD_DIR)/stage4-linux-quantum.txt
	grep -Fx 'SCHEMA=ntnative.stage4.quantum-observation.v1' $(BUILD_DIR)/stage4-linux-quantum.txt
	grep -Fx 'RESULT=PASS' $(BUILD_DIR)/stage4-linux-quantum.txt
	grep -Fx 'NT_QUANTUM_VERIFIED=NO' $(BUILD_DIR)/stage4-linux-quantum.txt
	cat $(BUILD_DIR)/stage4-linux-quantum.txt

benchmark: $(BUILD_DIR)/counter-bench
	$(BUILD_DIR)/counter-bench

install: $(BUILD_DIR)/ntnative-environment $(BUILD_DIR)/ntnative-registry $(BUILD_DIR)/ntnative-provision $(BUILD_DIR)/ntnative-session $(BUILD_DIR)/ntnative-library $(BUILD_DIR)/ntnative-profile $(BUILD_DIR)/ntnative-deps $(BUILD_DIR)/ntnative-open $(BUILD_DIR)/nt-native-probe $(BUILD_DIR)/pe-isolated-run $(BUILD_DIR)/nt-vulkan-probe $(BUILD_DIR)/pe-import-audit $(BUILD_DIR)/nt-dos83-mediator $(BUILD_DIR)/nt-dos83-landlock $(BUILD_DIR)/nt-object-broker $(DOS83_FUSE_TARGET)
	install -D -m 0755 "$(BUILD_DIR)/nt-native-probe" "$(DESTDIR)$(BINDIR)/nt-native-probe"
	install -D -m 0755 "$(BUILD_DIR)/pe-isolated-run" "$(DESTDIR)$(BINDIR)/pe-isolated-run"
	install -D -m 0755 "$(BUILD_DIR)/ntnative-open" "$(DESTDIR)$(BINDIR)/ntnative-open"
	install -D -m 0755 "$(BUILD_DIR)/ntnative-deps" "$(DESTDIR)$(BINDIR)/ntnative-deps"
	install -D -m 0755 "$(BUILD_DIR)/ntnative-profile" "$(DESTDIR)$(BINDIR)/ntnative-profile"
	install -D -m 0755 "$(BUILD_DIR)/ntnative-session" "$(DESTDIR)$(BINDIR)/ntnative-session"
	install -D -m 0755 "$(BUILD_DIR)/ntnative-library" "$(DESTDIR)$(BINDIR)/ntnative-library"
	install -D -m 0755 "$(BUILD_DIR)/ntnative-environment" "$(DESTDIR)$(BINDIR)/ntnative-environment"
	install -D -m 0755 "$(BUILD_DIR)/ntnative-registry" "$(DESTDIR)$(BINDIR)/ntnative-registry"
	install -D -m 0755 "$(BUILD_DIR)/ntnative-provision" "$(DESTDIR)$(BINDIR)/ntnative-provision"
	install -D -m 0755 "$(BUILD_DIR)/nt-vulkan-probe" "$(DESTDIR)$(BINDIR)/nt-vulkan-probe"
	install -D -m 0755 "$(BUILD_DIR)/pe-import-audit" "$(DESTDIR)$(BINDIR)/pe-import-audit"
	install -D -m 0755 "$(BUILD_DIR)/nt-dos83-mediator" "$(DESTDIR)$(BINDIR)/nt-dos83-mediator"
	install -D -m 0755 "$(BUILD_DIR)/nt-dos83-landlock" "$(DESTDIR)$(BINDIR)/nt-dos83-landlock"
	install -D -m 0755 scripts/nt-fs-supervisor.py "$(DESTDIR)$(BINDIR)/nt-fs-supervisor"
	install -D -m 0755 "$(BUILD_DIR)/nt-object-broker" "$(DESTDIR)$(BINDIR)/nt-object-broker"
ifneq ($(strip $(FUSE3_LIBS)),)
	install -D -m 0755 "$(BUILD_DIR)/nt-dos83-fuse" "$(DESTDIR)$(BINDIR)/nt-dos83-fuse"
endif

# Explicit opt-in installer. Does NOT create a service account, migrate
# backing, modify SELinux, enable units or grant client group membership.
.PHONY: install-fs4-storage-service
install-fs4-storage-service: $(BUILD_DIR)/nt-dos83-fuse $(BUILD_DIR)/nt-dos83-mediator $(BUILD_DIR)/nt-storage-handle-broker
	install -D -m 0755 "$(BUILD_DIR)/nt-dos83-fuse" "$(DESTDIR)$(PREFIX)/bin/nt-dos83-fuse"
	install -D -m 0755 "$(BUILD_DIR)/nt-dos83-mediator" "$(DESTDIR)$(PREFIX)/bin/nt-dos83-mediator"
	install -D -m 0755 "$(BUILD_DIR)/nt-storage-handle-broker" "$(DESTDIR)$(PREFIX)/bin/nt-storage-handle-broker"
	install -D -m 0755 scripts/nt-storage-service.py "$(DESTDIR)$(PREFIX)/libexec/ntnative-storage-service"
	install -D -m 0644 scripts/fs4_readonly_session.py "$(DESTDIR)$(PREFIX)/libexec/fs4_readonly_session.py"
	install -D -m 0755 scripts/fs4_snapshot.py "$(DESTDIR)$(PREFIX)/libexec/fs4_snapshot.py"
	install -D -m 0755 scripts/fs4_archive.py "$(DESTDIR)$(PREFIX)/libexec/fs4_archive.py"
	install -D -m 0755 scripts/nt-storage-control.py "$(DESTDIR)$(PREFIX)/bin/nt-storage-control"
	sed 's|@NT_PREFIX@|$(PREFIX)|g' packaging/systemd/ntnative-storage.service > "$(BUILD_DIR)/ntnative-storage.service"
	install -D -m 0644 "$(BUILD_DIR)/ntnative-storage.service" "$(DESTDIR)/usr/lib/systemd/system/ntnative-storage.service"
	install -D -m 0644 packaging/systemd/ntnative-storage.socket "$(DESTDIR)/usr/lib/systemd/system/ntnative-storage.socket"
	install -D -m 0644 packaging/systemd/ntnative-storage.sysusers "$(DESTDIR)/usr/lib/sysusers.d/ntnative-storage.conf"
	@echo 'INSTALLED only: administrator must provision dedicated UID, FUSE allow_other, and /etc/ntnative-storage.conf before enabling'

# Opt-in host integration kit; does not change all/check/install or the PE runtime.
.PHONY: check-nt-packages check-nt-packages-strict
check-nt-packages:
	$(MAKE) -C integration/nt-packages check
check-nt-packages-strict:
	$(MAKE) -C integration/nt-packages strict

# GameMode-inspired host-only per-launch I/O priority.
.PHONY: check-host-ioprio
check: check-host-ioprio
check-host-ioprio: $(BUILD_DIR)/host-ioprio-test
	$(BUILD_DIR)/host-ioprio-test

$(BUILD_DIR)/host-ioprio-test: tests/host_ioprio_test.c integration/nt-packages/packages/NT-Core/src/host_ioprio.c integration/nt-packages/include/nt_host_ioprio.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) -Iintegration/nt-packages/include tests/host_ioprio_test.c integration/nt-packages/packages/NT-Core/src/host_ioprio.c $(LDLIBS) -o "$@"

# Test-only D-Bus ABI double; never installed. Real pidfd/fork lifetime tested.
.PHONY: check-host-session
check: check-host-session
check-host-session: $(BUILD_DIR)/host-session-test $(BUILD_DIR)/host-session-fake/libsystemd.so.0
	timeout 45s python3 tests/host_session_test.py "$(BUILD_DIR)/host-session-test" "$(BUILD_DIR)/host-session-fake"

$(BUILD_DIR)/host-session-test: tests/host_session_test.c integration/nt-packages/packages/NT-Core/src/host_session.c integration/nt-packages/include/nt_host_session.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) -Iintegration/nt-packages/include tests/host_session_test.c integration/nt-packages/packages/NT-Core/src/host_session.c -ldl $(LDLIBS) -o "$@"

$(BUILD_DIR)/host-session-fake/libsystemd.so.0: tests/host_session_fake_bus.c | $(BUILD_DIR)
	mkdir -p "$(BUILD_DIR)/host-session-fake"
	$(CC) $(CPPFLAGS) $(WARN_CFLAGS) $(CFLAGS) -fPIC -shared $(LDFLAGS) "$<" -o "$@"

# NT-Application (UMU-inspired): native host orchestration, not a PE backend.
.PHONY: check-nt-application
all: $(BUILD_DIR)/ntnative-open
check: check-nt-application
$(BUILD_DIR)/ntnative-open: integration/nt-packages/packages/NT-Application/integration/ntnative-open | $(BUILD_DIR)
	install -m 0755 "$<" "$@"
check-nt-application: $(BUILD_DIR)/ntnative-open
	python3 -W error::ResourceWarning tests/nt_application_test.py "$(BUILD_DIR)/ntnative-open"

# NT-Application (Winetricks-inspired): explicit recipe provisioning and native PE regression.
.PHONY: check-nt-dependencies check-nt-dependencies-pe
all: $(BUILD_DIR)/ntnative-deps
# Run both P0 diagnostics even if either fails. Preserve nonzero results.
# The same mutant assertions are used by check-pe-core-objects.
.PHONY: check-pe-mutants check-m7-stabilization
$(BUILD_DIR)/mutant-contract-fixture.exe: tests/pe/mutant_contract_fixture.c tests/pe/core_objects_fixture.c $(BUILD_DIR)/fixture-nt_core.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" $(BUILD_DIR)/fixture-nt_core.a -lkernel32
check-pe-mutants: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/mutant-contract-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/mutant-contract-fixture.exe
check-m7-stabilization: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/mutant-contract-fixture.exe $(BUILD_DIR)/ntnative-deps $(BUILD_DIR)/ntnative-open
	@tls=0; mutant=0; \
	    $(MAKE) --no-print-directory check-nt-dependencies || tls=$$?; \
	    $(MAKE) --no-print-directory check-pe-mutants || mutant=$$?; \
	    printf 'M7 stabilization: TLS=%s MUTANT=%s\n' "$$tls" "$$mutant"; \
	    test "$$tls" = 0 && test "$$mutant" = 0
check: check-m7-stabilization
$(BUILD_DIR)/ntnative-deps: integration/nt-packages/packages/NT-Application/integration/ntnative-deps | $(BUILD_DIR)
	install -m 0755 "$<" "$@"
check-nt-dependencies: $(BUILD_DIR)/ntnative-deps $(BUILD_DIR)/ntnative-open
	python3 -W error::ResourceWarning tests/nt_dependencies_test.py "$(BUILD_DIR)/ntnative-deps" "$(BUILD_DIR)/ntnative-open"
check-pe-dll-graph: check-nt-dependencies-pe
check-nt-dependencies-pe: $(BUILD_DIR)/ntnative-deps $(BUILD_DIR)/pe-import-audit $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/guest-loader-static.exe $(BUILD_DIR)/guest_companion.dll
	python3 -W error::ResourceWarning tests/nt_dependencies_pe_test.py "$(BUILD_DIR)/ntnative-deps" "$(BUILD_DIR)/pe-import-audit" "$(BUILD_DIR)/pe-external-host" "$(BUILD_DIR)/guest-loader-static.exe" "$(BUILD_DIR)/guest_companion.dll"

# NT-Application (Bottles-inspired): config lifecycle, no backing storage changes.
.PHONY: check-nt-profiles
all: $(BUILD_DIR)/ntnative-profile
check: check-nt-profiles
$(BUILD_DIR)/ntnative-profile: integration/nt-packages/packages/NT-Application/integration/ntnative-profile | $(BUILD_DIR)
	install -m 0755 "$<" "$@"
check-nt-profiles: $(BUILD_DIR)/ntnative-profile $(BUILD_DIR)/ntnative-open $(BUILD_DIR)/ntnative-deps
	python3 -W error::ResourceWarning tests/nt_profile_test.py "$(BUILD_DIR)/ntnative-profile" "$(BUILD_DIR)/ntnative-open"

# NT-Application (Bottles phase 2): sessions, library and configuration history.
.PHONY: check-nt-bottles-lifecycle
all: $(BUILD_DIR)/ntnative-session $(BUILD_DIR)/ntnative-library
check: check-nt-bottles-lifecycle
$(BUILD_DIR)/ntnative-session: integration/nt-packages/packages/NT-Application/integration/ntnative-session | $(BUILD_DIR)
	install -m 0755 "$<" "$@"
$(BUILD_DIR)/ntnative-library: integration/nt-packages/packages/NT-Application/integration/ntnative-library | $(BUILD_DIR)
	install -m 0755 "$<" "$@"
check-nt-bottles-lifecycle: $(BUILD_DIR)/ntnative-session $(BUILD_DIR)/ntnative-library $(BUILD_DIR)/ntnative-profile $(BUILD_DIR)/ntnative-open
	python3 -W error::ResourceWarning tests/nt_bottles_lifecycle_test.py "$(BUILD_DIR)"

# NT-Application provisioning and limited offline environment maintenance.
.PHONY: check-nt-environment check-host-profile-policy check-nt-dll-native-only
all: $(BUILD_DIR)/ntnative-environment $(BUILD_DIR)/ntnative-registry $(BUILD_DIR)/ntnative-provision
check: check-nt-environment check-host-profile-policy
$(BUILD_DIR)/ntnative-environment: integration/nt-packages/packages/NT-Application/integration/ntnative-environment | $(BUILD_DIR)
	install -m 0755 "$<" "$@"
$(BUILD_DIR)/ntnative-registry: integration/nt-packages/packages/NT-Application/integration/ntnative-registry | $(BUILD_DIR)
	install -m 0755 "$<" "$@"
$(BUILD_DIR)/ntnative-provision: integration/nt-packages/packages/NT-Application/integration/ntnative-provision | $(BUILD_DIR)
	install -m 0755 "$<" "$@"
check-nt-environment: $(BUILD_DIR)/ntnative-environment $(BUILD_DIR)/ntnative-registry $(BUILD_DIR)/ntnative-provision $(BUILD_DIR)/ntnative-open $(BUILD_DIR)/ntnative-profile $(BUILD_DIR)/ntnative-deps $(BUILD_DIR)/ntnative-session $(BUILD_DIR)/nt-registry-provision-probe
	python3 -W error::ResourceWarning tests/nt_environment_test.py "$(BUILD_DIR)" "--probe=$(BUILD_DIR)/nt-registry-provision-probe"
$(BUILD_DIR)/nt-registry-provision-probe: tests/nt_registry_provision_probe.c $(RUNTIME_OBJECTS) src/runtime/registry.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"
$(BUILD_DIR)/host-profile-policy-test: tests/host_profile_policy_test.c src/runtime/host_profile_policy.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) "$<" -o "$@"
check-host-profile-policy: $(BUILD_DIR)/host-profile-policy-test
	"$(BUILD_DIR)/host-profile-policy-test"
$(BUILD_DIR)/runtime-d3d12_linux.o: src/runtime/nt_kernel_event.h
$(BUILD_DIR)/runtime-d3d12_linux.o $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/pe-async-supervisor-host $(BUILD_DIR)/pe-isolated-run: src/runtime/host_profile_policy.h
check-pe-dll-graph: check-nt-dll-native-only
check-nt-dll-native-only: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/guest-loader-static.exe $(BUILD_DIR)/guest_companion.dll
	@status=0; SDL_VIDEODRIVER=offscreen NT_HOST_DLL_NATIVE_ONLY=guest_companion.dll "$(BUILD_DIR)/pe-external-host" "$(BUILD_DIR)/guest-loader-static.exe" || status=$$?; test $$status -eq 3

# Real runtime registry and loader ownership checks (not mocks).
.PHONY: check-nt-registry-mutation check-nt-loader-ownership
check: check-nt-registry-mutation
check-nt-registry-mutation: $(BUILD_DIR)/registry-mutation-test $(BUILD_DIR)/ntnative-registry
	"$(BUILD_DIR)/registry-mutation-test"
	python3 -W error::ResourceWarning tests/nt_wine_registry_test.py "$(BUILD_DIR)/ntnative-registry"
$(BUILD_DIR)/registry-mutation-test: tests/registry_mutation_test.c $(RUNTIME_OBJECTS) src/runtime/registry.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"
check-pe-dll-graph: check-nt-loader-ownership
$(BUILD_DIR)/loader-ownership-test: tests/loader_ownership_test.c src/pe/image.c src/pe/dll_graph.c $(RUNTIME_OBJECTS) $(PE_IMAGE_HEADERS) src/pe/dll_graph.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime -Isrc/pe $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) $(filter %.c %.o,$^) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"
check-nt-loader-ownership: $(BUILD_DIR)/loader-ownership-test $(BUILD_DIR)/guest_companion.dll
	mkdir -p "$(BUILD_DIR)/loader-ownership"
	cp "$(BUILD_DIR)/guest_companion.dll" "$(BUILD_DIR)/loader-ownership/msimg32.dll"
	cp "$(BUILD_DIR)/guest_companion.dll" "$(BUILD_DIR)/loader-ownership/guest_companion.dll"
	"$(BUILD_DIR)/loader-ownership-test" "$(BUILD_DIR)/loader-ownership"
	cp "$(BUILD_DIR)/guest_companion.dll" "$(BUILD_DIR)/loader-ownership/unlisted.dll"
	python3 -c 'import hashlib,pathlib,subprocess,sys; sys.exit(subprocess.call([sys.argv[1],sys.argv[2],hashlib.sha256(pathlib.Path(sys.argv[3]).read_bytes()).hexdigest()]))' "$(BUILD_DIR)/loader-ownership-test" "$(BUILD_DIR)/loader-ownership" "$(BUILD_DIR)/guest_companion.dll"

.PHONY: check-nt-verified-installer
check: check-nt-verified-installer
check-nt-verified-installer: $(BUILD_DIR)/ntnative-provision
	python3 -W error::ResourceWarning tests/nt_verified_installer_test.py "$(BUILD_DIR)/ntnative-provision"

$(BUILD_DIR)/loader-ownership-test: src/runtime/host_profile_policy.h

# Model 5 provider set admission: host parser and exact-byte PE fixture.
.PHONY: check-nt-provider-lock
check: check-nt-provider-lock
$(BUILD_DIR)/provider-lock-test: tests/provider_lock_test.c src/runtime/provider_lock.h src/runtime/host_profile_policy.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) "$<" -lcrypto -o "$@"
check-nt-provider-lock: $(BUILD_DIR)/provider-lock-test
	"$(BUILD_DIR)/provider-lock-test"
$(BUILD_DIR)/pe-external-host $(BUILD_DIR)/pe-async-supervisor-host $(BUILD_DIR)/pe-isolated-run $(BUILD_DIR)/loader-ownership-test: src/runtime/provider_lock.h

# Authority-side offline FS4 capture: no mount or privileges required for the fixture.
.PHONY: check-fs4-snapshot
check: check-fs4-snapshot
check-fs4-snapshot:
	PYTHONDONTWRITEBYTECODE=1 python3 -W error::ResourceWarning -m unittest discover -s tests -p 'test_fs4_snapshot.py'

$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-automation.o: src/runtime/automation.h


# Native CFB/MSI fixtures and installer assertions. The distribution
# msitools generator/reader remains an independent differential probe.
.PHONY: check-nt-msi-payload check-nt-msi-payload-required
check-nt-msi-payload check-nt-msi-payload-required: $(BUILD_DIR)/ntnative-provision $(BUILD_DIR)/ntnative-deps $(BUILD_DIR)/ntnative-environment $(BUILD_DIR)/ntnative-profile $(BUILD_DIR)/ntnative-session $(BUILD_DIR)/ntnative-open $(BUILD_DIR)/ntnative-registry
check-nt-msi-payload:
	PYTHONDONTWRITEBYTECODE=1 python3 -W error::ResourceWarning tests/test_native_msi.py
	python3 -W error::ResourceWarning tests/nt_msi_payload_test.py "$(BUILD_DIR)" --native-fixtures
# Physical acceptance uses pinned and independently generated native bytes.
# External generator failure remains visible; reader and both engine runs gate.
MSI_REFERENCE_BUNDLE := tests/reference/msi-reference.json
check-nt-msi-payload-required:
	PYTHONDONTWRITEBYTECODE=1 python3 -W error::ResourceWarning tests/test_msi_provider_trust.py
	PYTHONDONTWRITEBYTECODE=1 python3 -W error::ResourceWarning tests/test_native_msi.py
	@generator=0; reader=0; engine=0; native=0; recovery=0; \
	    PYTHONDONTWRITEBYTECODE=1 python3 tests/msi_fixture_support.py diagnose || generator=$$?; \
	    PYTHONDONTWRITEBYTECODE=1 python3 tests/msi_fixture_support.py read --reference-bundle "$(MSI_REFERENCE_BUNDLE)" || reader=$$?; \
	    PYTHONDONTWRITEBYTECODE=1 python3 -W error::ResourceWarning tests/nt_msi_payload_test.py "$(BUILD_DIR)" --require-msitools --reference-bundle "$(MSI_REFERENCE_BUNDLE)" || engine=$$?; \
	    PYTHONDONTWRITEBYTECODE=1 python3 -W error::ResourceWarning tests/nt_msi_payload_test.py "$(BUILD_DIR)" --require-msitools --native-fixtures || native=$$?; \
	    PYTHONDONTWRITEBYTECODE=1 python3 tests/msibuild_recovery.py || recovery=$$?; \
	    printf 'MSI_RESULT GENERATOR=%s READER=%s ENGINE=%s NATIVE_GENERATOR_ENGINE=%s EXTERNAL_RECOVERY=%s\n' "$$generator" "$$reader" "$$engine" "$$native" "$$recovery"; \
	    test "$$reader" = 0 && test "$$engine" = 0 && test "$$native" = 0 && test "$$recovery" = 0

# Independent external-generator recovery gate, no privileged operations.
.PHONY: check-msibuild-recovery
check-msibuild-recovery:
	PYTHONDONTWRITEBYTECODE=1 python3 tests/msibuild_recovery.py

# Independent toolchain probe; no installer code or guest privilege changes.
.PHONY: diagnose-nt-msi-generator
diagnose-nt-msi-generator:
	PYTHONDONTWRITEBYTECODE=1 python3 tests/msi_fixture_support.py diagnose


# Model 6 direct presentation capability test. Explicitly separate from
# the guest's DXGI fixture and from the CPU readback diagnostics.
.PHONY: check-graphics-direct
ifneq ($(strip $(VKD3D_LIBS)),)
$(BUILD_DIR)/nt-graphics-direct-probe: src/tools/graphics_direct_probe.c src/runtime/host_profile_policy.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) -Isrc/runtime $(VKD3D_CFLAGS) $(DESKTOP_CFLAGS) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) "$<" $(VKD3D_LIBS) $(DESKTOP_LIBS) -o "$@"
check-graphics-direct: $(BUILD_DIR)/nt-graphics-direct-probe
	timeout 45s $(BUILD_DIR)/nt-graphics-direct-probe
else
check-graphics-direct:
	@echo 'Direct graphics check requires libvkd3d, Vulkan and SDL2 development files.' >&2
	@exit 1
endif

.PHONY: check-nt-kernel-event check-nt-kernel-event-required
$(BUILD_DIR)/nt-kernel-event-test: tests/nt_kernel_event_test.c src/runtime/nt_kernel_event.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) "$<" -pthread -o "$@"
check-nt-kernel-event: $(BUILD_DIR)/nt-kernel-event-test
	@status=0; timeout 10s "$(BUILD_DIR)/nt-kernel-event-test" || status=$$?; test $$status -eq 0 || test $$status -eq 77
check-nt-kernel-event-required: $(BUILD_DIR)/nt-kernel-event-test
	timeout 10s "$(BUILD_DIR)/nt-kernel-event-test"
check: check-nt-kernel-event check-lab-device-diagnostics check-core-policy

.PHONY: check-core-policy check-runtime-core check-scheduler-positive-required check-multigroup-synthetic-inheritance
check-core-policy:
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_core_acceptance.py
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_legacy_junction_backing.py

# All ordinary regressions still run; nonzero exit and unrecognized skips block.
check-runtime-core:
	+bash scripts/run-core-acceptance.sh $(MAKE) --no-print-directory --output-sync=target check check-pe check-pe-import

# Explicit opt-in; caller must already possess reversible nice permissions.
# Never use sudo or grant permissions in the repository test.
check-scheduler-positive-required: $(BUILD_DIR)/process-priority-multithread-test $(BUILD_DIR)/dynamic-priority-boost-test
	test "$$(id -u)" != 0
	NT_REQUIRE_POSITIVE_MULTITHREAD_PRIORITY=1 timeout 20s $(BUILD_DIR)/process-priority-multithread-test
	NT_NATIVE_EXPERIMENTAL_BOOST=1 NT_REQUIRE_POSITIVE_BOOST=1 timeout 20s $(BUILD_DIR)/dynamic-priority-boost-test

$(BUILD_DIR)/process-group-synthetic-inheritance-test: tests/process_group_inheritance_test.c tests/synthetic_group_scheduler.c $(RUNTIME_OBJECTS) src/runtime/sync.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) -DNT_SYNTHETIC_GROUP_INHERITANCE \
	    $(filter %.c %.o,$^) -Wl,--wrap=sched_getaffinity -Wl,--wrap=sched_setaffinity \
	    -Wl,--wrap=pthread_getaffinity_np -Wl,--wrap=pthread_setaffinity_np \
	    -Wl,--wrap=sched_getcpu -Wl,--wrap=pthread_create $(LDLIBS) $(RUNTIME_LIBS) -o "$@"

check-multigroup-synthetic-inheritance: $(BUILD_DIR)/process-group-synthetic-inheritance-test
	timeout 20s $(BUILD_DIR)/process-group-synthetic-inheritance-test
check: check-multigroup-synthetic-inheritance

# Diagnostics run under the existing Lab 1.0 without new privileges.
.PHONY: check-lab-device-diagnostics check-lab-kernel-devices
check-lab-device-diagnostics:
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_nt_mount_broker.py
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_lab_kernel_devices.py
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_lab_device_acceptance.py
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_lab_permissions.py
	PYTHONDONTWRITEBYTECODE=1 python3 scripts/lab-permissions.py --scope regression
	PYTHONDONTWRITEBYTECODE=1 python3 scripts/lab-kernel-devices.py

# The locally opted-in Lab device phase runs only these two native tests.
# Preserve independent outcomes and explicit skips even if one fails.
check-lab-kernel-devices: check-lab-device-diagnostics
	+PYTHONDONTWRITEBYTECODE=1 python3 scripts/run-lab-device-acceptance.py "$(MAKE)"

.PHONY: check-m6-benchmark-parser
check-m6-benchmark-parser:
	python3 tests/model6_present_benchmark_test.py
check: check-m6-benchmark-parser

# M7 reuse-first: native FAudio differential and real Win64 PE import.
.PHONY: check-x3daudio check-pe-x3daudio
ifneq ($(strip $(FAUDIO_LIBS)),)
$(BUILD_DIR)/x3daudio-test: tests/x3daudio_test.c $(RUNTIME_OBJECTS) src/runtime/x3daudio.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) $(WARN_CFLAGS) $(CFLAGS) $(FAUDIO_CFLAGS) $(LDFLAGS) $< $(RUNTIME_OBJECTS) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"
check-x3daudio: $(BUILD_DIR)/x3daudio-test
	$(BUILD_DIR)/x3daudio-test
check: check-x3daudio

$(BUILD_DIR)/fixture-x3daudio.a: tests/pe/x3daudio.def | $(BUILD_DIR)
	$(MINGW_DLLTOOL) -d "$<" -l "$@"
$(BUILD_DIR)/x3daudio-fixture.exe: tests/pe/x3daudio_fixture.c $(BUILD_DIR)/fixture-x3daudio.a $(BUILD_DIR)/fixture-memory.o | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" $^ -lkernel32
check-pe-x3daudio: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/x3daudio-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s \
	    $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/x3daudio-fixture.exe
else
check-x3daudio check-pe-x3daudio:
	@echo "FAudio development library required for M7 X3DAudio acceptance" >&2; exit 1
endif

# M7.1: consolidate existing advanced domains, no new runtime layer.
.PHONY: check-m7-app-lifecycle
$(BUILD_DIR)/profile-fail-fixture.exe: tests/pe/profile_fixture.c | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -DNT_FIXTURE_FAIL_AFTER_WRITE -o "$@" "$<" -lucrt
check-m7-app-lifecycle: $(BUILD_DIR)/pe-isolated-run $(BUILD_DIR)/profile-fixture.exe $(BUILD_DIR)/profile-fail-fixture.exe $(BUILD_DIR)/ntnative-open $(BUILD_DIR)/ntnative-profile $(BUILD_DIR)/ntnative-session $(BUILD_DIR)/ntnative-environment $(BUILD_DIR)/ntnative-provision $(BUILD_DIR)/ntnative-deps $(BUILD_DIR)/ntnative-registry
	PYTHONDONTWRITEBYTECODE=1 python3 -W error::ResourceWarning tests/test_m7_bwrap_preflight.py
	python3 tests/m7_application_lifecycle_test.py "$(BUILD_DIR)" $(if $(filter 1,$(NTSDL25_OFFLINE_LAB)),--build-private-sdl25)

# M7.2: SDL game controller provider, native differential and PE imports.
$(BUILD_DIR)/runtime-xinput_guest.o: override CPPFLAGS += $(DESKTOP_CFLAGS)
$(BUILD_DIR)/runtime-xinput_guest.o $(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-desktop.o: src/runtime/xinput_guest.h
.PHONY: check-xinput check-pe-xinput
$(BUILD_DIR)/xinput-test: tests/xinput_test.c $(RUNTIME_OBJECTS) src/runtime/xinput_guest.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(DESKTOP_CFLAGS) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) $< $(RUNTIME_OBJECTS) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"
check-xinput: $(BUILD_DIR)/xinput-test
	SDL_VIDEODRIVER=offscreen timeout 20s $(BUILD_DIR)/xinput-test
$(BUILD_DIR)/xinput-fixture.exe: tests/pe/xinput_fixture.c | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" -lxinput -lkernel32
check-pe-xinput: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/xinput-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/xinput-fixture.exe

# M7.2 real WinMM PCM stream through the SDL audio backend.
$(BUILD_DIR)/runtime-waveout_guest.o: override CPPFLAGS += $(DESKTOP_CFLAGS)
$(BUILD_DIR)/runtime-waveout_guest.o $(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-desktop.o: src/runtime/waveout_guest.h
.PHONY: check-pe-waveout
$(BUILD_DIR)/waveout-fixture.exe: tests/pe/waveout_fixture.c $(BUILD_DIR)/fixture-memory.o | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" $^ -lwinmm -lkernel32
check-pe-waveout: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/waveout-fixture.exe
	SDL_AUDIODRIVER=dummy SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/waveout-fixture.exe

# M7.2 native FAudio XAudio2 2.8/2.9 engine/voice ABI.
.PHONY: check-pe-xaudio
ifneq ($(strip $(FAUDIO_LIBS)),)
$(BUILD_DIR)/xaudio-fixture.exe: tests/pe/xaudio_fixture.c $(BUILD_DIR)/fixture-memory.o | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" $^ -lkernel32
check-pe-xaudio: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/xaudio-fixture.exe
	SDL_AUDIODRIVER=dummy SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 30s $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/xaudio-fixture.exe
else
check-pe-xaudio:
	@echo "FAudio development library required for XAudio2" >&2; exit 1
endif

# M7.2 shared-mode WASAPI render/capture via the native SDL backend.
$(BUILD_DIR)/runtime-audio_endpoint.o: override CPPFLAGS += $(DESKTOP_CFLAGS)
$(BUILD_DIR)/runtime-audio_endpoint.o $(BUILD_DIR)/runtime-wic.o $(BUILD_DIR)/runtime-desktop.o: src/runtime/audio_endpoint.h
$(BUILD_DIR)/runtime-audio_endpoint.o: src/runtime/sync.h
.PHONY: check-pe-wasapi
$(BUILD_DIR)/wasapi-fixture.exe: tests/pe/wasapi_fixture.c $(BUILD_DIR)/fixture-memory.o | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" $^ -lole32 -lkernel32
check-pe-wasapi: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/wasapi-fixture.exe
	SDL_AUDIODRIVER=dummy SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 30s $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/wasapi-fixture.exe

# M7.2 DirectInput8 shared SDL keyboard, mouse and joystick provider.
$(BUILD_DIR)/runtime-directinput_guest.o: src/runtime/sync.h src/runtime/directinput_haptic.h
$(BUILD_DIR)/runtime-directinput_guest.o: override CPPFLAGS += $(DESKTOP_CFLAGS)
$(BUILD_DIR)/runtime-directinput_guest.o $(BUILD_DIR)/runtime-desktop.o $(BUILD_DIR)/runtime-exports.o: src/runtime/directinput_guest.h
.PHONY: check-pe-dinput check-dinput
$(BUILD_DIR)/dinput-test: tests/dinput_test.c $(RUNTIME_OBJECTS) src/runtime/directinput_guest.h src/runtime/directinput_haptic.h src/runtime/sync.h | $(BUILD_DIR)
	$(CC) $(CPPFLAGS) $(INCLUDES) -Isrc/runtime $(DESKTOP_CFLAGS) $(WARN_CFLAGS) $(CFLAGS) $(LDFLAGS) $< $(RUNTIME_OBJECTS) $(LDLIBS) $(RUNTIME_LIBS) -o "$@"
check-dinput: $(BUILD_DIR)/dinput-test
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s $(BUILD_DIR)/dinput-test
$(BUILD_DIR)/dinput-fixture.exe: tests/pe/dinput_fixture.c $(BUILD_DIR)/fixture-memory.o | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" $^ -ldinput8 -lkernel32
check-pe-dinput: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/dinput-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/dinput-fixture.exe

$(BUILD_DIR)/runtime-raw_input.o: src/runtime/directinput_guest.h src/runtime/raw_input.h

# M7.3 actual TCP/UDP loopback through Winsock2 PE scatter/gather.
.PHONY: check-pe-winsock2
$(BUILD_DIR)/winsock2-fixture.exe: tests/pe/winsock2_fixture.c $(BUILD_DIR)/fixture-memory.o | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" $^ -lws2_32 -lkernel32
check-pe-winsock2: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/winsock2-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/winsock2-fixture.exe

.PHONY: check-pe-registry-values
$(BUILD_DIR)/registry-values-fixture.exe: tests/pe/registry_values_fixture.c $(BUILD_DIR)/fixture-memory.o | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" $^ -ladvapi32 -lkernel32
check-pe-registry-values: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/registry-values-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/registry-values-fixture.exe

# M7.3.2: Win64 token and ACL contract using imported advapi32 functions.
$(BUILD_DIR)/runtime-nt_acl_engine.o $(BUILD_DIR)/runtime-nt_acl_policy.o: src/runtime/nt_uidm.h
$(BUILD_DIR)/runtime-guest_security.o: src/runtime/nt_uidm.h src/runtime/guest_security.h src/runtime/nt_acl_engine.h src/runtime/sync.h src/runtime/nt_services.h src/runtime/winbase.h
$(BUILD_DIR)/runtime-exports.o $(BUILD_DIR)/runtime-guest_files.o: src/runtime/guest_security.h
.PHONY: check-pe-guest-security
$(BUILD_DIR)/guest-security-fixture.exe: tests/pe/guest_security_fixture.c | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" -ladvapi32 -lkernel32
check-pe-guest-security: $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/guest-security-fixture.exe
	SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 timeout 20s $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/guest-security-fixture.exe
check: check-pe-guest-security

# M7.3 differential observations, controlled PE only.
.PHONY: check-nt-differential check-pe-mutant-differential
check-nt-differential:
	PYTHONDONTWRITEBYTECODE=1 python3 tools/test_nt_differential.py
	PYTHONDONTWRITEBYTECODE=1 python3 tests/test_lab_omissions.py
$(BUILD_DIR)/mutant-differential-fixture.exe: tests/pe/mutant_differential_fixture.c $(BUILD_DIR)/fixture-nt_core.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" $(BUILD_DIR)/fixture-nt_core.a -lkernel32
check-pe-mutant-differential: check-nt-differential $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/mutant-differential-fixture.exe
	PYTHONDONTWRITEBYTECODE=1 python3 tools/run_mutant_differential.py "$(BUILD_DIR)/pe-external-host" "$(BUILD_DIR)/mutant-differential-fixture.exe" tests/reference/windows-26300-mutant-query.jsonl "$(BUILD_DIR)/mutant-differential" --require-all
check: check-pe-mutant-differential

# Probe 1.1: independent Registry differential gate, original input matrices.
.PHONY: check-pe-registry-differential
$(BUILD_DIR)/registry-differential-fixture.exe: tests/pe/registry_differential_fixture.c $(BUILD_DIR)/fixture-memory.o | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" $^ -ladvapi32 -lkernel32
check-pe-registry-differential: check-nt-differential $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/registry-differential-fixture.exe
	PYTHONDONTWRITEBYTECODE=1 python3 tools/run_mutant_differential.py "$(BUILD_DIR)/pe-external-host" "$(BUILD_DIR)/registry-differential-fixture.exe" tests/reference/windows-26300-registry-matrix.jsonl "$(BUILD_DIR)/registry-differential" --require-all
# Preserve both exit statuses even if registry PE admission fails.
.PHONY: check-m73-registry-priority
check-m73-registry-priority: $(BUILD_DIR)/thread-affinity-test $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/registry-differential-fixture.exe
	@registry=0; priority=0; \
	    $(MAKE) --no-print-directory check-pe-registry-differential || registry=$$?; \
	    timeout 20s $(BUILD_DIR)/thread-affinity-test || priority=$$?; \
	    printf 'M7.3 diagnostics: REGISTRY=%s PRIORITY=%s\n' "$$registry" "$$priority"; \
	    test "$$registry" = 0 && test "$$priority" = 0
check: check-m73-registry-priority

# Reproduce the Fedora service's inherited nice without changing any
# scheduler privileges. The fixture validates exact host TID state.
.PHONY: check-thread-affinity-inherited
check-thread-affinity-inherited: $(BUILD_DIR)/thread-affinity-test
	nice -n 10 timeout 20s $(BUILD_DIR)/thread-affinity-test

.PHONY: check-process-priority-inherited
check-process-priority-inherited: $(BUILD_DIR)/process-priority-class-test $(BUILD_DIR)/process-priority-multithread-test
	nice -n 10 timeout 20s $(BUILD_DIR)/process-priority-class-test
	NT_TEST_INHERITED_PRIORITY=1 nice -n 10 timeout 20s $(BUILD_DIR)/process-priority-multithread-test
	nice -n 19 timeout 20s $(BUILD_DIR)/process-priority-class-test
	NT_TEST_INHERITED_PRIORITY=1 nice -n 19 timeout 20s $(BUILD_DIR)/process-priority-multithread-test
check: check-process-priority-inherited

# Probe 1.1: original memory and normal token comparisons.
.PHONY: check-pe-memory-differential report-pe-security-differential
$(BUILD_DIR)/memory-differential-fixture.exe: tests/pe/memory_differential_fixture.c tests/pe/differential_emit.h $(BUILD_DIR)/fixture-memory.o $(BUILD_DIR)/fixture-nt_core.a | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" $(BUILD_DIR)/fixture-memory.o $(BUILD_DIR)/fixture-nt_core.a -lkernel32
$(BUILD_DIR)/security-differential-fixture.exe: tests/pe/security_differential_fixture.c tests/pe/differential_emit.h $(BUILD_DIR)/fixture-memory.o | $(BUILD_DIR)
	$(MINGW_CC) $(WARN_CFLAGS) $(PE_FIXTURE_CFLAGS) $(PE_FIXTURE_LDFLAGS) -o "$@" "$<" $(BUILD_DIR)/fixture-memory.o -ladvapi32 -lkernel32
check-pe-memory-differential: check-nt-differential $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/memory-differential-fixture.exe
	PYTHONDONTWRITEBYTECODE=1 python3 tools/run_mutant_differential.py "$(BUILD_DIR)/pe-external-host" "$(BUILD_DIR)/memory-differential-fixture.exe" tests/reference/windows-26300-memory.jsonl "$(BUILD_DIR)/memory-differential" --require-all
# This is a report, not a parity gate. The Default vs Limited token
# difference is deliberately visible and must not be hidden or elevated.
report-pe-security-differential: check-nt-differential $(BUILD_DIR)/pe-external-host $(BUILD_DIR)/security-differential-fixture.exe
	PYTHONDONTWRITEBYTECODE=1 python3 tools/run_mutant_differential.py "$(BUILD_DIR)/pe-external-host" "$(BUILD_DIR)/security-differential-fixture.exe" tests/reference/windows-26300-security.jsonl "$(BUILD_DIR)/security-differential" --standalone-security
check: check-pe-memory-differential report-pe-security-differential

endif # NT_LAB_REGRESSION_WRAPPER
