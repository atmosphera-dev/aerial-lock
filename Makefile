PREFIX ?= /usr
VERSION ?=
export VERSION
DATADIR ?= $(PREFIX)/share/aerial-lock
BINDIR ?= $(PREFIX)/bin
LIBEXECDIR ?= $(PREFIX)/libexec/aerial-lock
AUTH_HELPER = $(LIBEXECDIR)/aerial-lock-auth
EMERGENCY_CLIENT = $(LIBEXECDIR)/aerial-lock-emergency
MEDIA_PROBE = $(LIBEXECDIR)/aerial-media-probe
PLUGINROOT ?= $(PREFIX)/lib/aerial-lock/qt-plugins
INTERACTIVE_ROOT ?= $(PREFIX)/lib/aerial-lock/interactive
BUILD_SETTINGS ?= 1
ifeq ($(BUILD_SETTINGS),1)
SETTINGS_TARGET := settings/aerial-settings
else ifneq ($(BUILD_SETTINGS),0)
$(error BUILD_SETTINGS must be 0 or 1)
endif
PAMDIR ?= /etc/pam.d
CONFDIR ?= $(DATADIR)/Config
I18NDIR ?= $(CONFDIR)/i18n

PAM_MAX_RESP_SIZE ?=
# Validate the raw Make value before it can become compiler/shell syntax.
# In particular, do not expand a supplied $(shell ...) while checking it.
AUTH_LIMIT_OVERRIDE := $(value PAM_MAX_RESP_SIZE)
auth_non_digits = $(subst 9,,$(subst 8,,$(subst 7,,$(subst 6,,$(subst 5,,$(subst 4,,$(subst 3,,$(subst 2,,$(subst 1,,$(subst 0,,$(1)))))))))))
ifneq ($(AUTH_LIMIT_OVERRIDE),)
ifneq ($(call auth_non_digits,$(AUTH_LIMIT_OVERRIDE)),)
$(error PAM_MAX_RESP_SIZE must be a positive decimal integer without leading zeroes)
endif
ifneq ($(words $(AUTH_LIMIT_OVERRIDE)),1)
$(error PAM_MAX_RESP_SIZE must be a positive decimal integer without leading zeroes)
endif
ifneq ($(filter 0%,$(AUTH_LIMIT_OVERRIDE)),)
$(error PAM_MAX_RESP_SIZE must be a positive decimal integer without leading zeroes)
endif
AUTH_LIMIT_CPPFLAGS := -DAERIAL_AUTH_MAX_RESP_SIZE_OVERRIDE=$(AUTH_LIMIT_OVERRIDE)
endif
DEBUG_DISMISS ?= 0
DEBUG_VERBOSE ?= 0

# Qt's protected data symbols require PIC, including LTO's link-time codegen.
# Keep every object and final link of the Qt consumers on the same model.
QT_PIC_FLAGS := -fPIC
NATIVE_DEPFLAGS := -MMD -MP
# PAM's header-derived default is a build input even though it is a system
# header. Consumers of the response bound must invalidate alongside metadata.
AUTH_LIMIT_DEPFLAGS := -MD -MP

WAYLAND_PROTOCOLS ?= /usr/share/wayland-protocols
SESSION_LOCK_XML := $(WAYLAND_PROTOCOLS)/staging/ext-session-lock/ext-session-lock-v1.xml
IDLE_NOTIFY_XML := $(WAYLAND_PROTOCOLS)/staging/ext-idle-notify/ext-idle-notify-v1.xml

# Native objects stay inside this tree (gitignored, removed by `clean`), so
# concurrent builds of different checkouts never share or mix objects, and
# nothing is written to a global temporary directory. Every native rule
# honours the standard CPPFLAGS/CFLAGS/CXXFLAGS/LDFLAGS (e.g. makepkg's
# hardening flags).
OBJDIR ?= build
UNLOCK_OBJS := $(OBJDIR)/aerial-unlock-proto.o $(OBJDIR)/aerial-unlock-main.o
SNAPSHOT_OBJS := $(OBJDIR)/owned-directory.o $(OBJDIR)/content-snapshot.o $(OBJDIR)/clip-details.o
SUPERVISOR_OBJS := $(OBJDIR)/aerial-supervisor-proto.o $(OBJDIR)/aerial-supervisor-main.o $(OBJDIR)/config-document.o $(SNAPSHOT_OBJS)
GUARD_OBJS := $(OBJDIR)/connection-guard.o
CONFIG_OBJS := $(OBJDIR)/config-document.o
CONTENT_OBJS := $(SNAPSHOT_OBJS) $(OBJDIR)/source-resolver.o $(OBJDIR)/catalogue-strings.o $(OBJDIR)/cache-store.o
PROBE_OBJS := $(OBJDIR)/media-probe.o
LOCK_LAUNCHER_OBJS := $(OBJDIR)/lock-launcher.o
IDLE_OBJS := $(OBJDIR)/aerial-idle-main.o $(OBJDIR)/aerial-idle-proto.o $(LOCK_LAUNCHER_OBJS) $(CONFIG_OBJS)
LOCKER_OBJS := $(OBJDIR)/aerial-locker-main.o $(OBJDIR)/locker1-state.o $(OBJDIR)/supervisor-query.o $(LOCK_LAUNCHER_OBJS)
COMPANION_CONTENT_OBJS := $(CONTENT_OBJS) $(OBJDIR)/http-operation.o $(OBJDIR)/manifest-store.o $(OBJDIR)/local-probe.o $(OBJDIR)/transfer.o $(OBJDIR)/planner-state.o $(OBJDIR)/acquisition-planner.o $(OBJDIR)/transfer-queue.o $(OBJDIR)/activity-log.o
COMPANION_OBJS := $(OBJDIR)/aerial-main.o $(OBJDIR)/config-repository.o $(OBJDIR)/aerial-service.o $(OBJDIR)/companion_adaptor.o $(OBJDIR)/job-object.o $(OBJDIR)/job_adaptor.o $(OBJDIR)/policy-monitor.o $(OBJDIR)/acquisition-outcome.o $(CONFIG_OBJS) $(COMPANION_CONTENT_OBJS)
CLIENT_BUILD := $(OBJDIR)/client
empty :=
space := $(empty) $(empty)
shell_quote = '$(subst ','"'"',$(1))'
# Keep the actual compiler stable when a launcher is added to CXX. Changing
# CMAKE_CXX_COMPILER to the wrapper resets CMake's cache and drops its arguments.
# CXX is a program chain followed by compiler options. The final program is
# the compiler; preceding programs are launchers, not compiler arguments.
cxx_programs = $(if $(strip $(1)),$(if $(filter -%,$(firstword $(1))),,$(firstword $(1)) $(call cxx_programs,$(wordlist 2,$(words $(1)),$(1)))))
cxx_arguments = $(if $(strip $(1)),$(if $(filter -%,$(firstword $(1))),$(1),$(call cxx_arguments,$(wordlist 2,$(words $(1)),$(1)))))
CMAKE_CXX_PROGRAMS = $(strip $(call cxx_programs,$(CXX)))
CMAKE_CXX_COMPILER = $(lastword $(CMAKE_CXX_PROGRAMS))
CMAKE_CXX_LAUNCHER = $(subst $(space),;,$(filter-out $(CMAKE_CXX_COMPILER),$(CMAKE_CXX_PROGRAMS)))
CMAKE_CXX_ARGUMENTS = $(call cxx_arguments,$(CXX))
CLIENT_ARCHIVE := $(CLIENT_BUILD)/libaerial-client.a
SETTINGS_BUILD := $(OBJDIR)/settings
CLI_OBJS := $(OBJDIR)/aerialctl.o
AUTH_OBJS := $(OBJDIR)/aerial-lock-auth.o
EMERGENCY_OBJS := $(OBJDIR)/emergency-main.o $(OBJDIR)/emergency-wayland.o $(OBJDIR)/emergency-render.o $(OBJDIR)/emergency-input.o $(OBJDIR)/emergency-proto.o $(OBJDIR)/auth-client.o
STILL_IMAGE_SOURCES := common/still-image.cpp common/still-image.h common/still-image-resolver.cpp common/still-image-resolver.h
PLAYABLE_VIDEO_SOURCES := common/playable-videos.cpp common/playable-videos.h common/still-record.h common/content-snapshot.cpp common/content-snapshot.h common/clip-details.cpp common/clip-details.h
APPEARANCE_SOURCES := common/appearance-portal.cpp common/appearance-portal.h common/async-dbus.h
INPUT_OBJS := $(OBJDIR)/surface-input.o $(OBJDIR)/auth-context.o $(OBJDIR)/auth-client.o $(OBJDIR)/power-actions.o $(OBJDIR)/local-config.o $(OBJDIR)/local-content.o $(OBJDIR)/companion-hint.o $(SNAPSHOT_OBJS) $(OBJDIR)/still-image.o $(OBJDIR)/still-image-resolver.o $(OBJDIR)/moc-still-image-resolver.o $(CONFIG_OBJS)
INPUT_OBJS += $(OBJDIR)/format-settings.o $(OBJDIR)/formats.o
INPUT_OBJS += $(OBJDIR)/appearance-portal.o $(OBJDIR)/desktop-appearance.o $(OBJDIR)/moc-appearance-portal.o $(OBJDIR)/moc-desktop-appearance.o
INPUT_OBJS += $(OBJDIR)/output-power.o $(OBJDIR)/moc-output-power.o $(OBJDIR)/playable-videos.o
INPUT_OBJS += $(OBJDIR)/display-sleep.o $(OBJDIR)/moc-display-sleep.o
INPUT_OBJS += $(OBJDIR)/system-monitor-sleep-reader.o $(OBJDIR)/moc-system-monitor-sleep-reader.o $(OBJDIR)/system-monitor-sleep.o $(OBJDIR)/idle-tool-config.o
INPUT_OBJS += $(OBJDIR)/segment-still.o $(OBJDIR)/moc-segment-still.o $(OBJDIR)/local-probe.o
GUARD_PLUGIN := native/qt-plugins/generic/libAerialLockConnectionGuard.so
INPUT_PLUGIN := native/qt-plugins/generic/libAerialLockSurfaceInput.so

.PHONY: all install uninstall dev clean pam-limits build-flags force-native-config

all: pam-limits build-flags recovery/aerial-unlock supervisor/aerial-lock-supervisor idle/aerial-idle locker/aerial-locker native/aerial-lock-auth emergency/aerial-lock-emergency $(GUARD_PLUGIN) $(INPUT_PLUGIN) companion/aerial companion/aerial-media-probe cli/aerialctl $(SETTINGS_TARGET)

# Let the compiler own the complete transitive header graph. Private flags do
# not leak into shared code-generation/config prerequisites or link commands.
NATIVE_OBJS := $(sort $(UNLOCK_OBJS) $(SUPERVISOR_OBJS) $(GUARD_OBJS) $(IDLE_OBJS) $(LOCKER_OBJS) $(AUTH_OBJS) $(EMERGENCY_OBJS) $(COMPANION_OBJS) $(PROBE_OBJS) $(CLI_OBJS) $(INPUT_OBJS))
AUTH_LIMIT_OBJS := $(AUTH_OBJS) $(EMERGENCY_OBJS) $(OBJDIR)/auth-context.o
$(NATIVE_OBJS): private override CPPFLAGS += $(if $(filter $@,$(AUTH_LIMIT_OBJS)),$(AUTH_LIMIT_DEPFLAGS),$(NATIVE_DEPFLAGS)) $(AUTH_LIMIT_CPPFLAGS)
-include $(wildcard $(OBJDIR)/*.d)

# Make cannot see variable changes in a command line. One content-stable
# prerequisite records the effective native configuration, so an incremental
# install cannot reuse objects compiled for a different prefix or flag set.
define NATIVE_CONFIG
CC=$(CC)
CXX=$(CXX)
CPPFLAGS=$(CPPFLAGS)
CFLAGS=$(CFLAGS)
CXXFLAGS=$(CXXFLAGS)
LDFLAGS=$(LDFLAGS)
QT_PIC_FLAGS=$(QT_PIC_FLAGS)
NATIVE_DEPFLAGS=$(NATIVE_DEPFLAGS)
AUTH_LIMIT_DEPFLAGS=$(AUTH_LIMIT_DEPFLAGS)
DATADIR=$(DATADIR)
BINDIR=$(BINDIR)
LIBEXECDIR=$(LIBEXECDIR)
AUTH_HELPER=$(AUTH_HELPER)
EMERGENCY_CLIENT=$(EMERGENCY_CLIENT)
MEDIA_PROBE=$(MEDIA_PROBE)
PLUGINROOT=$(PLUGINROOT)
PAM_MAX_RESP_SIZE=$(AUTH_LIMIT_OVERRIDE)
endef

$(OBJDIR):
	@mkdir -p $@

$(OBJDIR)/native-config: force-native-config | $(OBJDIR)
	$(file >$@.tmp,$(NATIVE_CONFIG))
	@cmp -s $@.tmp $@ && rm -f $@.tmp || mv -f $@.tmp $@

$(NATIVE_OBJS): $(OBJDIR)/native-config

# The same header and override compile metadata and every native consumer.
# Publish content-stably even for direct binary targets, not just `all`.
$(OBJDIR)/gen-pam-limits: gen-pam-limits.c native/auth-limits.h $(OBJDIR)/native-config
	$(CC) $(CPPFLAGS) $(AUTH_LIMIT_DEPFLAGS) $(AUTH_LIMIT_CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $<

pam-limits: $(OBJDIR)/gen-pam-limits
	@$(OBJDIR)/gen-pam-limits > Config/pam-limits.json.tmp
	@cmp -s Config/pam-limits.json.tmp Config/pam-limits.json && rm -f Config/pam-limits.json.tmp || mv -f Config/pam-limits.json.tmp Config/pam-limits.json

native/aerial-lock-auth emergency/aerial-lock-emergency $(INPUT_PLUGIN): | pam-limits

# Phony on purpose, same rationale as pam-limits: the values come from the
# environment, which Make cannot express as a file prerequisite. The two
# flags are independent — DEBUG_VERBOSE=1 alone gives a chatty build with no
# authentication bypass.
build-flags:
	@printf '{ "debugAllowDismiss": %s, "verbose": %s }\n' \
		$(if $(filter 1,$(DEBUG_DISMISS)),true,false) \
		$(if $(filter 1,$(DEBUG_VERBOSE)),true,false) > Config/build-flags.json
	@cat Config/build-flags.json

recovery/ext-session-lock-v1-client.h: $(SESSION_LOCK_XML)
	wayland-scanner client-header $< $@

recovery/ext-session-lock-v1-protocol.c: $(SESSION_LOCK_XML)
	wayland-scanner private-code $< $@

$(OBJDIR)/aerial-unlock-proto.o: recovery/ext-session-lock-v1-protocol.c
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< \
		$$(pkg-config --cflags wayland-client) -o $@

$(OBJDIR)/aerial-unlock-main.o: recovery/aerial-unlock.cpp recovery/ext-session-lock-v1-client.h native/recovery-channel.h
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -Irecovery \
		$$(pkg-config --cflags wayland-client) -o $@

recovery/aerial-unlock: $(UNLOCK_OBJS)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o $@ $(OBJDIR)/aerial-unlock-main.o $(OBJDIR)/aerial-unlock-proto.o \
		$$(pkg-config --libs wayland-client)

supervisor/ext-session-lock-v1-client.h: $(SESSION_LOCK_XML)
	wayland-scanner client-header $< $@

supervisor/ext-session-lock-v1-protocol.c: $(SESSION_LOCK_XML)
	wayland-scanner private-code $< $@

supervisor/aerial-lock-supervisor.moc: supervisor/aerial-lock-supervisor.cpp
	/usr/lib/qt6/moc $< -o $@

$(OBJDIR)/aerial-supervisor-proto.o: supervisor/ext-session-lock-v1-protocol.c
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(QT_PIC_FLAGS) -c $< \
		$$(pkg-config --cflags wayland-client) -o $@

$(OBJDIR)/aerial-supervisor-main.o: supervisor/aerial-lock-supervisor.cpp supervisor/emergency-settings.h supervisor/aerial-lock-supervisor.moc supervisor/ext-session-lock-v1-client.h native/shell-dir.h common/config-document.h common/content-snapshot.h
	@mkdir -p $(@D)
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< -Isupervisor \
		-DAERIAL_LOCK_DEFAULT_SHELL='"$(DATADIR)"' \
		-DAERIAL_LOCK_DEFAULT_RUNNER='"$(LIBEXECDIR)/aerial-lock-run"' \
		-DAERIAL_LOCK_DEFAULT_PLUGIN_ROOT='"$(PLUGINROOT)"' \
		-DAERIAL_LOCK_DEFAULT_EMERGENCY='"$(EMERGENCY_CLIENT)"' \
		$$(pkg-config --cflags Qt6Core Qt6DBus wayland-client) -o $@

native/connection-guard.moc: native/connection-guard.cpp native/connection-guard.json
	/usr/lib/qt6/moc $$(pkg-config --cflags Qt6Core Qt6Gui wayland-client) $< -o $@

$(OBJDIR)/connection-guard.o: native/connection-guard.cpp native/connection-guard.moc native/connection-guard.json
	@mkdir -p $(@D)
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -pthread -c $< \
		$$(pkg-config --cflags Qt6Core Qt6Gui wayland-client) -o $@

$(GUARD_PLUGIN): $(GUARD_OBJS)
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) $(QT_PIC_FLAGS) -shared -pthread -o $@ $(GUARD_OBJS) \
		$$(pkg-config --libs Qt6Core Qt6Gui wayland-client) -ldl

supervisor/aerial-lock-supervisor: $(SUPERVISOR_OBJS)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) $(QT_PIC_FLAGS) -o $@ $(SUPERVISOR_OBJS) \
		$$(pkg-config --libs Qt6Core Qt6DBus wayland-client)

native/surface-input.moc: native/surface-input.cpp native/surface-input.h native/surface-input.json native/auth-context.h native/power-actions.h native/local-config.h native/local-content.h native/companion-client.h native/formats.h native/segment-still.h
	/usr/lib/qt6/moc $$(pkg-config --cflags Qt6Quick) $< -o $@

$(OBJDIR)/surface-input.o: native/surface-input.cpp native/surface-input.h native/surface-input.moc native/power-actions.h native/output-power.h native/local-config.h native/local-content.h native/companion-client.h $(OBJDIR)/native-config
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Quick Qt6DBus) -o $@

native/auth-context.moc: native/auth-context.h
	/usr/lib/qt6/moc $$(pkg-config --cflags Qt6Core) $< -o $@

$(OBJDIR)/auth-context.o: native/auth-context.cpp native/auth-context.h native/auth-context.moc native/auth-client.h native/auth-protocol.h $(OBJDIR)/native-config
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< \
		-DAERIAL_LOCK_AUTH_HELPER='"$(AUTH_HELPER)"' $$(pkg-config --cflags Qt6Core) -o $@

$(OBJDIR)/auth-client.o: native/auth-client.c native/auth-client.h native/auth-protocol.h $(OBJDIR)/native-config
	$(CC) -std=c11 $(CPPFLAGS) $(CFLAGS) $(QT_PIC_FLAGS) -c $< -o $@

$(OBJDIR)/aerial-lock-auth.o: native/aerial-lock-auth.c native/auth-protocol.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

native/power-actions.moc: native/power-actions.h
	/usr/lib/qt6/moc $$(pkg-config --cflags Qt6Core Qt6DBus) $< -o $@

$(OBJDIR)/power-actions.o: native/power-actions.cpp native/power-actions.h native/power-actions.moc $(OBJDIR)/native-config
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Core Qt6DBus) -o $@

$(OBJDIR)/moc-appearance-portal.cpp: common/appearance-portal.h | $(OBJDIR)
	/usr/lib/qt6/moc $$(pkg-config --cflags Qt6Core Qt6DBus) $< -o $@

$(OBJDIR)/moc-desktop-appearance.cpp: native/desktop-appearance.h common/appearance-portal.h | $(OBJDIR)
	/usr/lib/qt6/moc $$(pkg-config --cflags Qt6Core Qt6DBus) $< -o $@

$(OBJDIR)/appearance-portal.o: $(APPEARANCE_SOURCES) $(OBJDIR)/native-config
$(OBJDIR)/desktop-appearance.o: native/desktop-appearance.cpp native/desktop-appearance.h common/appearance-portal.h $(OBJDIR)/native-config
$(OBJDIR)/moc-appearance-portal.o: $(OBJDIR)/moc-appearance-portal.cpp $(OBJDIR)/native-config
$(OBJDIR)/moc-desktop-appearance.o: $(OBJDIR)/moc-desktop-appearance.cpp $(OBJDIR)/native-config
$(filter %appearance-portal.o %desktop-appearance.o,$(INPUT_OBJS)):
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $(filter %.cpp,$^) $$(pkg-config --cflags Qt6Core Qt6DBus) -o $@

$(OBJDIR)/moc-output-power.cpp: native/output-power.h | $(OBJDIR)
	/usr/lib/qt6/moc $$(pkg-config --cflags Qt6Gui) $< -o $@

$(OBJDIR)/output-power.o: native/output-power.cpp native/output-power.h $(OBJDIR)/native-config
$(OBJDIR)/moc-output-power.o: $(OBJDIR)/moc-output-power.cpp $(OBJDIR)/native-config
$(filter %output-power.o,$(INPUT_OBJS)):
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $(filter %.cpp,$^) $$(pkg-config --cflags Qt6Gui) -o $@

$(OBJDIR)/moc-display-sleep.cpp: native/display-sleep.h | $(OBJDIR)
	/usr/lib/qt6/moc $$(pkg-config --cflags Qt6Core) $< -o $@

$(OBJDIR)/display-sleep.o: native/display-sleep.cpp native/display-sleep.h common/sleep-target.h $(OBJDIR)/native-config
$(OBJDIR)/moc-display-sleep.o: $(OBJDIR)/moc-display-sleep.cpp $(OBJDIR)/native-config
$(filter %display-sleep.o,$(INPUT_OBJS)):
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $(filter %.cpp,$^) $$(pkg-config --cflags Qt6Network) -o $@

$(OBJDIR)/moc-segment-still.cpp: native/segment-still.h | $(OBJDIR)
	/usr/lib/qt6/moc $$(pkg-config --cflags Qt6Quick) $< -o $@

$(OBJDIR)/segment-still.o: native/segment-still.cpp native/segment-still.h companion/local-probe.h common/still-record.h
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -DAERIAL_MEDIA_PROBE_PATH='"$(MEDIA_PROBE)"' \
		-c $< $$(pkg-config --cflags Qt6Quick Qt6Concurrent) -o $@

$(OBJDIR)/moc-segment-still.o: $(OBJDIR)/moc-segment-still.cpp
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Quick) -o $@

native/aerial-lock-auth: $(AUTH_OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $< -lpam

emergency/ext-session-lock-v1-client.h: $(SESSION_LOCK_XML)
	wayland-scanner client-header $< $@

emergency/ext-session-lock-v1-protocol.c: $(SESSION_LOCK_XML)
	wayland-scanner private-code $< $@

$(OBJDIR)/emergency-proto.o: emergency/ext-session-lock-v1-protocol.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< $$(pkg-config --cflags wayland-client) -o $@

$(OBJDIR)/emergency-main.o: emergency/aerial-lock-emergency.c emergency/locker.h emergency/ext-session-lock-v1-client.h native/auth-client.h native/auth-protocol.h
	$(CC) -std=c11 $(CPPFLAGS) $(CFLAGS) -c $< -Iemergency -DAERIAL_LOCK_AUTH_HELPER='"$(AUTH_HELPER)"' $$(pkg-config --cflags wayland-client xkbcommon) -o $@

$(OBJDIR)/emergency-%.o: emergency/%.c emergency/locker.h emergency/ext-session-lock-v1-client.h native/auth-client.h native/auth-protocol.h
	$(CC) -std=c11 $(CPPFLAGS) $(CFLAGS) -c $< -Iemergency $$(pkg-config --cflags wayland-client xkbcommon) -o $@

emergency/aerial-lock-emergency: $(EMERGENCY_OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(EMERGENCY_OBJS) -Wl,--as-needed $$(pkg-config --libs wayland-client xkbcommon)

$(INPUT_PLUGIN): $(INPUT_OBJS)
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) $(QT_PIC_FLAGS) -shared -o $@ $(INPUT_OBJS) $$(pkg-config --libs Qt6Quick Qt6DBus Qt6Network Qt6Concurrent) -ldl

$(OBJDIR)/system-monitor-sleep-reader.o: native/system-monitor-sleep-reader.cpp native/system-monitor-sleep-reader.h
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Core) -o $@

$(OBJDIR)/moc-system-monitor-sleep-reader.cpp: native/system-monitor-sleep-reader.h | $(OBJDIR)
	/usr/lib/qt6/moc $< -o $@

$(OBJDIR)/moc-system-monitor-sleep-reader.o: $(OBJDIR)/moc-system-monitor-sleep-reader.cpp
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Core) -o $@

$(OBJDIR)/system-monitor-sleep.o: common/system-monitor-sleep.cpp common/system-monitor-sleep.h common/idle-tool-config.h
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Core) -o $@

$(OBJDIR)/idle-tool-config.o: common/idle-tool-config.cpp common/idle-tool-config.h common/system-monitor-sleep.h
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Core) -o $@

idle/ext-idle-notify-v1-client.h: $(IDLE_NOTIFY_XML)
	wayland-scanner client-header $< $@

idle/ext-idle-notify-v1-protocol.c: $(IDLE_NOTIFY_XML)
	wayland-scanner private-code $< $@

idle/aerial-idle.moc: idle/aerial-idle.cpp
	/usr/lib/qt6/moc $< -o $@

$(OBJDIR)/aerial-idle-proto.o: idle/ext-idle-notify-v1-protocol.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags wayland-client) -o $@

$(OBJDIR)/lock-launcher.o: common/lock-launcher.cpp common/lock-launcher.h common/async-dbus.h
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Core Qt6DBus) -o $@

$(OBJDIR)/aerial-idle-main.o: idle/aerial-idle.cpp idle/aerial-idle.moc idle/ext-idle-notify-v1-client.h native/session-identity.h native/shell-dir.h common/config-document.h common/lock-launcher.h
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< -Iidle \
		-DAERIAL_IDLE_DATADIR='"$(DATADIR)"' -DAERIAL_IDLE_LOCK_COMMAND='"$(BINDIR)/aerial-lock"' \
		$$(pkg-config --cflags Qt6Core Qt6DBus wayland-client) -o $@

idle/aerial-idle: $(IDLE_OBJS)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) $(QT_PIC_FLAGS) -o $@ $(IDLE_OBJS) $$(pkg-config --libs Qt6Core Qt6DBus wayland-client)

locker/aerial-locker.moc: locker/aerial-locker.cpp
	/usr/lib/qt6/moc $< -o $@

$(OBJDIR)/aerial-locker-main.o: locker/aerial-locker.cpp locker/aerial-locker.moc common/lock-launcher.h common/locker1-state.h common/supervisor-query.h common/async-dbus.h native/session-identity.h native/shell-dir.h
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< \
		-DAERIAL_LOCKER_DATADIR='"$(DATADIR)"' -DAERIAL_LOCKER_COMMAND='"$(BINDIR)/aerial-lock"' \
		$$(pkg-config --cflags Qt6Core Qt6DBus wayland-client) -o $@

$(OBJDIR)/locker1-state.o: common/locker1-state.cpp common/locker1-state.h
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Core) -o $@

$(OBJDIR)/supervisor-query.o: common/supervisor-query.cpp common/supervisor-query.h
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Core Qt6DBus) -o $@

locker/aerial-locker: $(LOCKER_OBJS)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) $(QT_PIC_FLAGS) -o $@ $(LOCKER_OBJS) $$(pkg-config --libs Qt6Core Qt6DBus wayland-client)

$(OBJDIR)/config-document.o: common/config-document.cpp common/config-document.h $(OBJDIR)/native-config
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Core) -o $@

$(OBJDIR)/local-config.moc: native/local-config.h | $(OBJDIR)
	/usr/lib/qt6/moc $< -o $@

$(OBJDIR)/local-config.o: native/local-config.cpp native/local-config.h common/config-document.h $(OBJDIR)/local-config.moc $(OBJDIR)/native-config
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -I$(OBJDIR) -c $< $$(pkg-config --cflags Qt6Core) -o $@

$(OBJDIR)/moc-still-image-resolver.cpp: common/still-image-resolver.h | $(OBJDIR)
	/usr/lib/qt6/moc $< -o $@

$(OBJDIR)/moc-still-image-resolver.o: $(OBJDIR)/moc-still-image-resolver.cpp $(OBJDIR)/native-config
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Gui) -o $@

$(OBJDIR)/still-image.o: common/still-image.cpp common/still-image.h $(OBJDIR)/native-config
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Gui) -o $@

$(OBJDIR)/still-image-resolver.o: common/still-image-resolver.cpp common/still-image-resolver.h $(OBJDIR)/native-config
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Gui) -o $@

$(OBJDIR)/local-content.moc: native/local-content.h | $(OBJDIR)
	/usr/lib/qt6/moc $< -o $@

$(OBJDIR)/formats.moc: native/formats.h | $(OBJDIR)
	/usr/lib/qt6/moc $< -o $@

$(OBJDIR)/formats.o: native/formats.cpp native/formats.h common/format-settings.h $(OBJDIR)/formats.moc
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -I$(OBJDIR) -c $< $$(pkg-config --cflags Qt6Core) -o $@

$(OBJDIR)/format-settings.o: common/format-settings.cpp common/format-settings.h
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Core) -o $@

$(OBJDIR)/local-content.o: native/local-content.cpp native/local-content.h common/content-snapshot.h common/daylight-record.h $(OBJDIR)/local-content.moc $(OBJDIR)/native-config
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -I$(OBJDIR) -c $< $$(pkg-config --cflags Qt6Core) -o $@

$(OBJDIR)/companion-client.moc: native/companion-client.h | $(OBJDIR)
	/usr/lib/qt6/moc $< -o $@

$(OBJDIR)/companion-hint.o: native/companion-client.cpp native/companion-client.h common/config-document.h $(OBJDIR)/companion-client.moc $(OBJDIR)/native-config
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -I$(OBJDIR) -DAERIAL_COMPANION_DATADIR='"$(DATADIR)"' -c $< $$(pkg-config --cflags Qt6Core Qt6DBus) -o $@

$(OBJDIR)/config-repository.moc: companion/config-repository.h | $(OBJDIR)
	/usr/lib/qt6/moc $< -o $@

$(OBJDIR)/service.moc: companion/service.h | $(OBJDIR)
	/usr/lib/qt6/moc $< -o $@

$(OBJDIR)/companion_adaptor.cpp $(OBJDIR)/companion_adaptor.h &: dbus/org.aeriallock.Aerial1.xml | $(OBJDIR)
	/usr/lib/qt6/bin/qdbusxml2cpp -m -a $(OBJDIR)/companion_adaptor -l Aerial::CompanionService -i companion/service.h $<

$(OBJDIR)/config-repository.o: companion/config-repository.cpp companion/config-repository.h common/config-document.h $(OBJDIR)/config-repository.moc
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -I$(OBJDIR) -c $< $$(pkg-config --cflags Qt6Core) -o $@

$(OBJDIR)/aerial-service.o: companion/service.cpp companion/service.h companion/config-repository.h companion/job-object.h companion/cache-store.h companion/transfer-queue.h companion/planner-state.h companion/policy-monitor.h common/dbus-types.h $(OBJDIR)/companion_adaptor.h $(OBJDIR)/service.moc
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -I. -I$(OBJDIR) -c $< $$(pkg-config --cflags Qt6Core Qt6DBus Qt6Network) -o $@

$(OBJDIR)/job_adaptor.cpp $(OBJDIR)/job_adaptor.h &: dbus/org.aeriallock.Aerial1.Job1.xml | $(OBJDIR)
	/usr/lib/qt6/bin/qdbusxml2cpp -m -a $(OBJDIR)/job_adaptor -l Aerial::JobObject -i companion/job-object.h $<

$(OBJDIR)/moc_job_adaptor.cpp: $(OBJDIR)/job_adaptor.h
	/usr/lib/qt6/moc $< -o $@

$(OBJDIR)/job_adaptor.o: $(OBJDIR)/job_adaptor.cpp $(OBJDIR)/job_adaptor.h $(OBJDIR)/moc_job_adaptor.cpp companion/job-object.h
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -I. -I$(OBJDIR) -c $< $$(pkg-config --cflags Qt6Core Qt6DBus) -o $@

$(OBJDIR)/job-object.o: companion/job-object.cpp companion/job-object.h $(OBJDIR)/job_adaptor.h $(OBJDIR)/job-object.moc
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -I. -I$(OBJDIR) -c companion/job-object.cpp $$(pkg-config --cflags Qt6Core Qt6DBus) -o $@

$(CLIENT_ARCHIVE): common/client/CMakeLists.txt $(wildcard common/client/*.cpp common/client/*.h) common/config-document.cpp common/config-document.h common/format-settings.cpp common/format-settings.h common/acquisition-outcome.cpp common/acquisition-outcome.h common/dbus-types.h dbus/org.aeriallock.Aerial1.xml dbus/org.aeriallock.Aerial1.Job1.xml $(OBJDIR)/native-config
	cmake -S common/client -B "$(CLIENT_BUILD)" -G Ninja -DCMAKE_CXX_COMPILER="$(CMAKE_CXX_COMPILER)" -DCMAKE_CXX_COMPILER_LAUNCHER="$(CMAKE_CXX_LAUNCHER)" -DCMAKE_CXX_FLAGS="$(CMAKE_CXX_ARGUMENTS) $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS)"
	cmake --build "$(CLIENT_BUILD)" -j2

$(OBJDIR)/aerialctl.o: cli/aerialctl.cpp $(CLIENT_ARCHIVE) common/config-document.h common/dbus-types.h native/shell-dir.h
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -I. -I"$(CLIENT_BUILD)" -DAERIAL_COMPANION_DATADIR='"$(DATADIR)"' -c cli/aerialctl.cpp $$(pkg-config --cflags Qt6Core Qt6DBus) -o $@

cli/aerialctl: $(CLI_OBJS) $(CLIENT_ARCHIVE)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) $(QT_PIC_FLAGS) -o $@ $(CLI_OBJS) $(CLIENT_ARCHIVE) $$(pkg-config --libs Qt6Core Qt6DBus)

define SETTINGS_CONFIG
$(NATIVE_CONFIG)
INTERACTIVE_ROOT=$(INTERACTIVE_ROOT)
CMAKE_PROJECT_InterActive_INCLUDE=$(CMAKE_PROJECT_InterActive_INCLUDE)
endef

$(OBJDIR)/settings-config: force-native-config | $(OBJDIR)
	$(file >$@.tmp,$(SETTINGS_CONFIG))
	@cmp -s $@.tmp $@ && rm -f $@.tmp || mv -f $@.tmp $@

ifeq ($(BUILD_SETTINGS),1)
# CMake/Ninja owns the complete resource graph; always enter its incremental build.
.PHONY: settings/aerial-settings
settings/aerial-settings: native/shell-dir.h common/bundled-themes.h $(CLIENT_ARCHIVE) $(OBJDIR)/settings-config
	cmake -S settings -B "$(SETTINGS_BUILD)" -G Ninja -DCMAKE_CXX_COMPILER="$(CMAKE_CXX_COMPILER)" -DCMAKE_CXX_COMPILER_LAUNCHER="$(CMAKE_CXX_LAUNCHER)" -DCMAKE_CXX_FLAGS="$(CMAKE_CXX_ARGUMENTS) $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS)" -DCMAKE_EXE_LINKER_FLAGS="$(LDFLAGS)" -DCMAKE_SHARED_LINKER_FLAGS="$(LDFLAGS)" -DCMAKE_MODULE_LINKER_FLAGS="$(LDFLAGS)" -DAERIAL_COMPANION_DATADIR="$(DATADIR)" -DAERIAL_CLIENT_ARCHIVE="$(abspath $(CLIENT_ARCHIVE))" -DCMAKE_INSTALL_PREFIX="$(PREFIX)" -DAERIAL_SETTINGS_BINDIR="$(BINDIR)" -DAERIAL_INTERACTIVE_ROOT="$(INTERACTIVE_ROOT)" \
		-DCMAKE_PROJECT_InterActive_INCLUDE="$(CMAKE_PROJECT_InterActive_INCLUDE)"
	cmake --build "$(SETTINGS_BUILD)" -j2
	@cmp -s "$(SETTINGS_BUILD)/aerial-settings" "$@" || cp "$(SETTINGS_BUILD)/aerial-settings" "$@"
	ln -sfn "$(abspath $(SETTINGS_BUILD)/interactive)" settings/interactive
else
settings/aerial-settings:
	@echo "Settings explicitly disabled by BUILD_SETTINGS=0" >&2; exit 1
endif

$(OBJDIR)/moc_companion_adaptor.cpp: $(OBJDIR)/companion_adaptor.h
	/usr/lib/qt6/moc $< -o $@

$(OBJDIR)/companion_adaptor.o: $(OBJDIR)/companion_adaptor.cpp $(OBJDIR)/companion_adaptor.h $(OBJDIR)/moc_companion_adaptor.cpp companion/service.h
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -I. -I$(OBJDIR) -c $< $$(pkg-config --cflags Qt6Core Qt6DBus) -o $@

$(OBJDIR)/policy-monitor.o: companion/policy-monitor.cpp companion/policy-monitor.h $(OBJDIR)/policy-monitor.moc
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -I$(OBJDIR) -c companion/policy-monitor.cpp $$(pkg-config --cflags Qt6Core Qt6DBus) -o $@

$(OBJDIR)/aerial-main.o: companion/main.cpp companion/config-repository.h companion/service.h companion/transfer-queue.h companion/policy-monitor.h common/config-document.h native/shell-dir.h
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -DAERIAL_COMPANION_DATADIR='"$(DATADIR)"' -DAERIAL_MEDIA_PROBE_PATH='"$(MEDIA_PROBE)"' -c $< $$(pkg-config --cflags Qt6Core Qt6DBus Qt6Network) -o $@

companion/aerial: $(COMPANION_OBJS)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) $(QT_PIC_FLAGS) -o $@ $(COMPANION_OBJS) $$(pkg-config --libs Qt6Core Qt6Gui Qt6DBus Qt6Network libarchive)

$(OBJDIR)/acquisition-outcome.o: common/acquisition-outcome.cpp common/acquisition-outcome.h
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Core) -o $@

$(OBJDIR)/%.moc: companion/%.h | $(OBJDIR)
	/usr/lib/qt6/moc $< -o $@

$(OBJDIR)/http-operation.o: companion/http-operation.cpp companion/http-operation.h companion/source-resolver.h $(OBJDIR)/http-operation.moc
$(OBJDIR)/manifest-store.o: companion/manifest-store.cpp companion/manifest-store.h companion/cache-store.h $(OBJDIR)/manifest-store.moc
$(OBJDIR)/local-probe.o: companion/local-probe.cpp companion/local-probe.h companion/poster-format.h common/still-record.h $(OBJDIR)/local-probe.moc
$(OBJDIR)/transfer.o: companion/transfer.cpp companion/transfer.h companion/cache-store.h companion/http-operation.h $(OBJDIR)/transfer.moc
$(OBJDIR)/planner-state.o: companion/planner-state.cpp companion/planner-state.h common/owned-directory.h
$(OBJDIR)/acquisition-planner.o: companion/acquisition-planner.cpp companion/acquisition-planner.h companion/planner-state.h companion/source-resolver.h
$(OBJDIR)/transfer-queue.o: companion/transfer-queue.cpp companion/transfer-queue.h companion/config-repository.h companion/acquisition-planner.h companion/manifest-store.h companion/transfer.h $(OBJDIR)/transfer-queue.moc

$(filter-out $(CONTENT_OBJS),$(COMPANION_CONTENT_OBJS)):
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -I$(OBJDIR) -c companion/$(notdir $(@:.o=.cpp)) $$(pkg-config --cflags Qt6Core Qt6Network) -o $@

$(OBJDIR)/owned-directory.o: common/owned-directory.cpp common/owned-directory.h
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Core) -o $@

$(OBJDIR)/content-snapshot.o: common/content-snapshot.cpp common/content-snapshot.h common/owned-directory.h common/clip-details.h
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Core) -o $@

$(OBJDIR)/playable-videos.o: common/playable-videos.cpp $(OBJDIR)/native-config
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Core) -o $@

$(OBJDIR)/clip-details.o: common/clip-details.cpp common/clip-details.h
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Core) -o $@

$(OBJDIR)/activity-log.o: companion/activity-log.cpp companion/activity-log.h companion/transfer-queue.h common/owned-directory.h common/acquisition-outcome.h
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Core) -o $@

$(OBJDIR)/catalogue-strings.o: companion/catalogue-strings.cpp companion/catalogue-strings.h
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Core) -o $@

$(OBJDIR)/source-resolver.o: companion/source-resolver.cpp companion/source-resolver.h companion/catalogue-strings.h common/content-snapshot.h
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Core libarchive) -o $@

$(OBJDIR)/cache-store.moc: companion/cache-store.h | $(OBJDIR)
	/usr/lib/qt6/moc $< -o $@

$(OBJDIR)/cache-store.o: companion/cache-store.cpp companion/cache-store.h companion/source-resolver.h common/owned-directory.h common/content-snapshot.h common/clip-details.h common/daylight-record.h common/still-record.h $(OBJDIR)/cache-store.moc
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -I$(OBJDIR) -c $< $$(pkg-config --cflags Qt6Core Qt6Gui) -o $@

$(OBJDIR)/media-probe.o: companion/media-probe.cpp companion/daylight-sampling.h companion/poster-frame.h companion/poster-format.h common/still-record.h
	$(CXX) -std=c++17 $(CPPFLAGS) $(CXXFLAGS) $(QT_PIC_FLAGS) -c $< $$(pkg-config --cflags Qt6Core libavformat libavcodec libavutil libswscale) -o $@

companion/aerial-media-probe: $(PROBE_OBJS)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) $(QT_PIC_FLAGS) -o $@ $(PROBE_OBJS) $$(pkg-config --libs Qt6Core libavformat libavcodec libavutil libswscale)

.PHONY: installed-wrappers
installed-wrappers: | $(OBJDIR)
	cmake $(call shell_quote,-DSOURCE=$(CURDIR)/aerial-lock) $(call shell_quote,-DOUTPUT=$(abspath $(OBJDIR))/aerial-lock) $(call shell_quote,-DPEER=$(BINDIR)/aerial-lock-supervisor) -P Scripts/render-installed-wrapper.cmake
	cmake $(call shell_quote,-DSOURCE=$(CURDIR)/Scripts/aerial-lock-fetch) $(call shell_quote,-DOUTPUT=$(abspath $(OBJDIR))/aerial-lock-fetch) $(call shell_quote,-DPEER=$(BINDIR)/aerialctl) -P Scripts/render-installed-wrapper.cmake

install: all installed-wrappers
	install -d "$(DESTDIR)$(DATADIR)"
	@if [ -n "$$VERSION" ]; then \
		printf '%s\n' "$$VERSION" > "$(DESTDIR)$(DATADIR)/VERSION" && \
		chmod 644 "$(DESTDIR)$(DATADIR)/VERSION"; \
	else \
		rm -f "$(DESTDIR)$(DATADIR)/VERSION"; \
	fi
	install -d "$(DESTDIR)$(DATADIR)/Modules/Lock"
	install -d "$(DESTDIR)$(DATADIR)/Services"
	install -d "$(DESTDIR)$(CONFDIR)"
	install -d "$(DESTDIR)$(I18NDIR)"
	install -d "$(DESTDIR)$(BINDIR)"
	install -m 644 shell.qml "$(DESTDIR)$(DATADIR)/shell.qml"
	install -m 644 Modules/Lock/qmldir "$(DESTDIR)$(DATADIR)/Modules/Lock/"
	install -m 644 Modules/Lock/Lock.qml "$(DESTDIR)$(DATADIR)/Modules/Lock/"
	install -m 644 Modules/Lock/LockContent.qml "$(DESTDIR)$(DATADIR)/Modules/Lock/"
	install -m 644 Modules/Lock/LockBackground.qml "$(DESTDIR)$(DATADIR)/Modules/Lock/"
	install -m 644 Modules/Lock/StillSlideshow.qml "$(DESTDIR)$(DATADIR)/Modules/Lock/"
	install -m 644 Modules/Lock/AccentSampler.qml "$(DESTDIR)$(DATADIR)/Modules/Lock/"
	install -m 644 Modules/Lock/AccentTone.js "$(DESTDIR)$(DATADIR)/Modules/Lock/"
	install -m 644 Modules/Lock/PlaybackDemand.js "$(DESTDIR)$(DATADIR)/Modules/Lock/"
	install -m 644 Modules/Lock/MonitorSleep.qml "$(DESTDIR)$(DATADIR)/Modules/Lock/"
	install -m 644 Modules/Lock/MonitorSleepLogic.js "$(DESTDIR)$(DATADIR)/Modules/Lock/"
	install -m 644 Modules/Lock/BackgroundChain.js "$(DESTDIR)$(DATADIR)/Modules/Lock/"
	install -m 644 Modules/Lock/ThemeHost.qml "$(DESTDIR)$(DATADIR)/Modules/Lock/"
	install -m 644 Modules/Lock/AuthField.qml "$(DESTDIR)$(DATADIR)/Modules/Lock/"
	install -m 644 Modules/Lock/AuthStatusCaption.qml "$(DESTDIR)$(DATADIR)/Modules/Lock/"
	install -m 644 Modules/Lock/LockMessage.qml Modules/Lock/MessagePolicy.js "$(DESTDIR)$(DATADIR)/Modules/Lock/"
	install -m 644 Modules/Lock/AuthEditor.qml Modules/Lock/AuthInputSink.qml "$(DESTDIR)$(DATADIR)/Modules/Lock/"
	install -m 644 Modules/Lock/AuthResponseBytes.js "$(DESTDIR)$(DATADIR)/Modules/Lock/"
	install -m 644 Modules/Lock/LockEscapeHandler.qml Modules/Lock/LockEscapePolicy.js "$(DESTDIR)$(DATADIR)/Modules/Lock/"
	install -m 644 Modules/Lock/Avatar.qml "$(DESTDIR)$(DATADIR)/Modules/Lock/"
	install -m 644 $(addprefix Modules/Lock/,MacintoshFonts.qml ClockFonts.qml ClockFonts.js ClockFontFace.qml FontFile.qml VideoDetails.qml DetailsLayer.qml DetailsPlacement.js MinimalPolicy.js) "$(DESTDIR)$(DATADIR)/Modules/Lock/"
	install -m 644 Modules/Lock/PowerActionControls.qml Modules/Lock/PowerActionButton.qml "$(DESTDIR)$(DATADIR)/Modules/Lock/"
	install -m 644 Modules/Lock/PowerActionMaterial.qml "$(DESTDIR)$(DATADIR)/Modules/Lock/"
	install -d "$(DESTDIR)$(DATADIR)/Themes"
	install -m 644 Themes/Macintosh.qml "$(DESTDIR)$(DATADIR)/Themes/"
	install -m 644 Themes/Windows7.qml "$(DESTDIR)$(DATADIR)/Themes/"
	install -m 644 Themes/MaterialYou.qml "$(DESTDIR)$(DATADIR)/Themes/"
	install -m 644 Themes/Enfield.qml "$(DESTDIR)$(DATADIR)/Themes/"
	install -m 644 Themes/Clockwork.qml "$(DESTDIR)$(DATADIR)/Themes/"
	install -m 644 Themes/Minimal.qml "$(DESTDIR)$(DATADIR)/Themes/"
	install -d "$(DESTDIR)$(DATADIR)/Themes/preview"
	install -m 644 Themes/preview/Scene.qml Themes/preview/PreviewContext.qml Themes/preview/PreviewContents.qml Themes/preview/MessageSample.js "$(DESTDIR)$(DATADIR)/Themes/preview/"
	# d44 font bundles + attribution/notices (OFL 1.1; see Themes/ATTRIBUTION.md)
	install -m 644 Themes/ATTRIBUTION.md "$(DESTDIR)$(DATADIR)/Themes/"
	install -d "$(DESTDIR)$(DATADIR)/Themes/fonts"
	install -m 644 Themes/fonts/catalog.json "$(DESTDIR)$(DATADIR)/Themes/fonts/"
	set -e; for dir in Themes/fonts/*/; do \
		target="$(DESTDIR)$(DATADIR)/$$dir"; \
		install -d "$$target"; \
		install -m 644 "$$dir"*.ttf "$${dir}OFL.txt" "$${dir}NOTICE" "$$target"; \
	done
	install -m 644 Services/qmldir "$(DESTDIR)$(DATADIR)/Services/"
	install -m 644 Services/Logger.qml "$(DESTDIR)$(DATADIR)/Services/"
	install -m 644 Services/ConfigStore.qml "$(DESTDIR)$(DATADIR)/Services/"
	install -m 644 Services/PamLimits.qml "$(DESTDIR)$(DATADIR)/Services/"
	install -m 644 Services/PamProbe.qml "$(DESTDIR)$(DATADIR)/Services/"
	install -m 644 Services/BuildFlags.qml "$(DESTDIR)$(DATADIR)/Services/"
	install -m 644 Services/Compositor.qml "$(DESTDIR)$(DATADIR)/Services/"
	install -m 644 Services/SourceCache.qml "$(DESTDIR)$(DATADIR)/Services/"
	install -m 644 Services/ClipCaptions.js "$(DESTDIR)$(DATADIR)/Services/"
	install -m 644 Services/ClipSegments.js "$(DESTDIR)$(DATADIR)/Services/"
	install -m 644 Services/ThemeSelection.js "$(DESTDIR)$(DATADIR)/Services/"
	install -m 644 Services/EpisodePlaylist.js "$(DESTDIR)$(DATADIR)/Services/"
	install -m 644 Services/LockContext.qml "$(DESTDIR)$(DATADIR)/Services/"
	install -m 644 Services/AuthInputState.qml "$(DESTDIR)$(DATADIR)/Services/"
	install -m 644 Services/EngagementReport.qml "$(DESTDIR)$(DATADIR)/Services/"
	install -d "$(DESTDIR)$(DATADIR)/Services/Compositor"
	install -m 644 Services/Compositor/HyprlandBackend.qml "$(DESTDIR)$(DATADIR)/Services/Compositor/"
	install -m 644 Config/defaults.json "$(DESTDIR)$(CONFDIR)/"
	install -m 644 Config/settings-schema.json "$(DESTDIR)$(CONFDIR)/"
	install -m 644 Config/apple-root.pem "$(DESTDIR)$(CONFDIR)/"
	install -m 644 Config/pam-limits.json "$(DESTDIR)$(CONFDIR)/"
	install -m 644 Config/build-flags.json "$(DESTDIR)$(CONFDIR)/"
	install -m 644 Config/i18n/en.json "$(DESTDIR)$(I18NDIR)/"
	install -m 755 "$(OBJDIR)/aerial-lock" "$(DESTDIR)$(BINDIR)/aerial-lock"
	install -m 755 cli/aerialctl "$(DESTDIR)$(BINDIR)/aerialctl"
ifeq ($(BUILD_SETTINGS),1)
	DESTDIR="$(DESTDIR)" cmake --install "$(SETTINGS_BUILD)" --component aerial-settings
	install -d "$(DESTDIR)$(PREFIX)/share/applications"
	install -m 644 data/org.aeriallock.AerialSettings.desktop "$(DESTDIR)$(PREFIX)/share/applications/"
	set -e; for size in 16 24 32 48 64 128 256 512; do \
		install -Dm644 "settings/assets/icons/$$size.png" "$(DESTDIR)$(PREFIX)/share/icons/hicolor/$${size}x$${size}/apps/org.aeriallock.AerialSettings.png"; \
	done
endif
	install -m 755 "$(OBJDIR)/aerial-lock-fetch" "$(DESTDIR)$(BINDIR)/aerial-lock-fetch"
	install -m 755 recovery/aerial-unlock "$(DESTDIR)$(BINDIR)/aerial-unlock"
	install -m 755 supervisor/aerial-lock-supervisor "$(DESTDIR)$(BINDIR)/aerial-lock-supervisor"
	install -m 755 idle/aerial-idle "$(DESTDIR)$(BINDIR)/aerial-idle"
	install -m 755 locker/aerial-locker "$(DESTDIR)$(BINDIR)/aerial-locker"
	install -d "$(DESTDIR)$(PREFIX)/lib/systemd/user" "$(DESTDIR)$(DATADIR)/examples"
	sed 's|@BINDIR@|$(BINDIR)|g' systemd/aerial-idle.service.in > $(OBJDIR)/aerial-idle.service
	install -m 644 $(OBJDIR)/aerial-idle.service "$(DESTDIR)$(PREFIX)/lib/systemd/user/"
	sed 's|@BINDIR@|$(BINDIR)|g' systemd/aerial-locker.service.in > $(OBJDIR)/aerial-locker.service
	install -m 644 $(OBJDIR)/aerial-locker.service "$(DESTDIR)$(PREFIX)/lib/systemd/user/"
	install -Dm644 dbus/app.atmosphera.Locker1.xml "$(DESTDIR)$(DATADIR)/dbus/app.atmosphera.Locker1.xml"
ifeq ($(BUILD_SETTINGS),1)
	sed 's|@BINDIR@|$(BINDIR)|g' systemd/aerial-tray.service.in > $(OBJDIR)/aerial-tray.service
	install -m 644 $(OBJDIR)/aerial-tray.service "$(DESTDIR)$(PREFIX)/lib/systemd/user/"
endif
	sed 's|@BINDIR@|$(BINDIR)|g' systemd/aerial.service.in > $(OBJDIR)/aerial.service
	install -m 644 $(OBJDIR)/aerial.service "$(DESTDIR)$(PREFIX)/lib/systemd/user/"
	install -d "$(DESTDIR)$(PREFIX)/lib/systemd/user/default.target.wants"
	ln -sfn ../aerial.service "$(DESTDIR)$(PREFIX)/lib/systemd/user/default.target.wants/aerial.service"
	install -m 644 examples/idle.json "$(DESTDIR)$(DATADIR)/examples/"
	install -d "$(DESTDIR)$(LIBEXECDIR)" "$(DESTDIR)$(PLUGINROOT)/generic"
	install -m 755 Scripts/aerial-lock-run "$(DESTDIR)$(LIBEXECDIR)/aerial-lock-run"
	install -m 755 native/aerial-lock-auth "$(DESTDIR)$(LIBEXECDIR)/aerial-lock-auth"
	install -m 755 companion/aerial "$(DESTDIR)$(BINDIR)/aerial"
	install -m 755 companion/aerial-media-probe "$(DESTDIR)$(LIBEXECDIR)/aerial-media-probe"
	install -d "$(DESTDIR)$(PREFIX)/share/dbus-1/interfaces"
	install -d "$(DESTDIR)$(PREFIX)/share/dbus-1/services"
	sed 's|@BINDIR@|$(BINDIR)|g' dbus/org.aeriallock.Aerial1.service.in > $(OBJDIR)/org.aeriallock.Aerial1.service
	install -m 644 $(OBJDIR)/org.aeriallock.Aerial1.service "$(DESTDIR)$(PREFIX)/share/dbus-1/services/"
ifeq ($(BUILD_SETTINGS),1)
	sed 's|@BINDIR@|$(BINDIR)|g' dbus/org.aeriallock.AerialSettings.service.in > $(OBJDIR)/org.aeriallock.AerialSettings.service
	install -m 644 $(OBJDIR)/org.aeriallock.AerialSettings.service "$(DESTDIR)$(PREFIX)/share/dbus-1/services/"
endif
	install -m 644 dbus/org.aeriallock.Aerial1.xml "$(DESTDIR)$(PREFIX)/share/dbus-1/interfaces/"
	install -m 644 dbus/org.aeriallock.Aerial1.Job1.xml "$(DESTDIR)$(PREFIX)/share/dbus-1/interfaces/"
	install -m 755 emergency/aerial-lock-emergency "$(DESTDIR)$(LIBEXECDIR)/aerial-lock-emergency"
	install -d "$(DESTDIR)$(DATADIR)/AerialLock/Native"
	install -m 644 AerialLock/Native/qmldir AerialLock/Native/native.qmltypes "$(DESTDIR)$(DATADIR)/AerialLock/Native/"
	install -d "$(DESTDIR)$(DATADIR)/AerialLock/Services" "$(DESTDIR)$(DATADIR)/AerialLock/Lock"
	install -m 644 AerialLock/Services/qmldir AerialLock/Services/*.qml "$(DESTDIR)$(DATADIR)/AerialLock/Services/"
	install -m 644 AerialLock/Lock/qmldir AerialLock/Lock/*.qml "$(DESTDIR)$(DATADIR)/AerialLock/Lock/"
	install -m 755 $(GUARD_PLUGIN) "$(DESTDIR)$(PLUGINROOT)/generic/"
	install -m 755 $(INPUT_PLUGIN) "$(DESTDIR)$(PLUGINROOT)/generic/"
	install -d "$(DESTDIR)$(PAMDIR)"
	install -m 644 pam.d/aerial-lock "$(DESTDIR)$(PAMDIR)/aerial-lock"
	install -d "$(DESTDIR)$(PREFIX)/share/licenses/aerial-lock"
	install -m 644 LICENSE docs/third-party-notices.md "$(DESTDIR)$(PREFIX)/share/licenses/aerial-lock/"

uninstall:
	DESTDIR="$(DESTDIR)" cmake -DBINDIR="$(BINDIR)" -DINTERACTIVE_ROOT="$(INTERACTIVE_ROOT)" -DLICENSE_ROOT="$(PREFIX)/share/licenses/aerial-lock/interactive" -P settings/uninstall-runtime.cmake
	rm -rf "$(DESTDIR)$(DATADIR)"
	rm -f "$(DESTDIR)$(BINDIR)/aerial-lock"
	rm -f "$(DESTDIR)$(BINDIR)/aerialctl"
	rm -f "$(DESTDIR)$(BINDIR)/aerial-settings" "$(DESTDIR)$(PREFIX)/share/applications/org.aeriallock.AerialSettings.desktop"
	rm -f "$(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/org.aeriallock.AerialSettings.svg" "$(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/status/org.aeriallock.AerialSettings-symbolic.svg"
	rm -f "$(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/status/org.aeriallock.AerialSettings-paused-symbolic.svg" "$(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/status/org.aeriallock.AerialSettings-attention-symbolic.svg"
	set -e; for size in 16 24 32 48 64 128 256 512; do \
		rm -f "$(DESTDIR)$(PREFIX)/share/icons/hicolor/$${size}x$${size}/apps/org.aeriallock.AerialSettings.png"; \
	done
	rm -f "$(DESTDIR)$(PREFIX)/lib/systemd/user/aerial-tray.service" "$(DESTDIR)$(PREFIX)/share/dbus-1/services/org.aeriallock.AerialSettings.service"
	rm -f "$(DESTDIR)$(BINDIR)/aerial-lock-fetch"
	rm -f "$(DESTDIR)$(BINDIR)/aerial-unlock"
	rm -f "$(DESTDIR)$(BINDIR)/aerial-lock-supervisor"
	rm -f "$(DESTDIR)$(BINDIR)/aerial-idle" "$(DESTDIR)$(PREFIX)/lib/systemd/user/aerial-idle.service"
	rm -f "$(DESTDIR)$(BINDIR)/aerial-locker" "$(DESTDIR)$(PREFIX)/lib/systemd/user/aerial-locker.service"
	rm -f "$(DESTDIR)$(PREFIX)/lib/systemd/user/default.target.wants/aerial.service" "$(DESTDIR)$(PREFIX)/lib/systemd/user/aerial.service"
	rm -f "$(DESTDIR)$(PREFIX)/share/dbus-1/services/org.aeriallock.Aerial1.service"
	rm -f "$(DESTDIR)$(LIBEXECDIR)/aerial-lock-run" "$(DESTDIR)$(PLUGINROOT)/generic/libAerialLockConnectionGuard.so"
	rm -f "$(DESTDIR)$(PLUGINROOT)/generic/libAerialLockSurfaceInput.so"
	rm -f "$(DESTDIR)$(LIBEXECDIR)/aerial-lock-auth"
	rm -f "$(DESTDIR)$(BINDIR)/aerial" "$(DESTDIR)$(PREFIX)/share/dbus-1/interfaces/org.aeriallock.Aerial1.xml"
	rm -f "$(DESTDIR)$(LIBEXECDIR)/aerial-media-probe"
	rm -f "$(DESTDIR)$(PREFIX)/share/dbus-1/interfaces/org.aeriallock.Aerial1.Job1.xml"
	rm -f "$(DESTDIR)$(LIBEXECDIR)/aerial-lock-emergency"
	rm -f "$(DESTDIR)$(PAMDIR)/aerial-lock"
	rm -f "$(DESTDIR)$(PREFIX)/share/licenses/aerial-lock/LICENSE" "$(DESTDIR)$(PREFIX)/share/licenses/aerial-lock/third-party-notices.md"

clean:
	$(if $(wildcard $(SETTINGS_BUILD)/build.ninja),cmake --build "$(SETTINGS_BUILD)" --target clean, :)
	rm -f settings/aerial-settings
	rm -f settings/interactive $(OBJDIR)/settings-config $(OBJDIR)/settings-config.tmp
	$(if $(wildcard $(CLIENT_BUILD)/build.ninja),cmake --build "$(CLIENT_BUILD)" --target clean, :)
	rm -f gen-pam-limits.tmp $(OBJDIR)/gen-pam-limits Config/pam-limits.json Config/pam-limits.json.tmp Config/build-flags.json
	rm -f recovery/aerial-unlock recovery/ext-session-lock-v1-client.h recovery/ext-session-lock-v1-protocol.c
	rm -f supervisor/aerial-lock-supervisor supervisor/aerial-lock-supervisor.moc supervisor/ext-session-lock-v1-client.h supervisor/ext-session-lock-v1-protocol.c
	rm -f native/connection-guard.moc $(GUARD_PLUGIN)
	rm -f native/surface-input.moc $(INPUT_PLUGIN) $(OBJDIR)/surface-input.o
	rm -f native/auth-context.moc native/aerial-lock-auth $(INPUT_OBJS) $(AUTH_OBJS)
	rm -f native/power-actions.moc
	rm -f $(OBJDIR)/moc-display-sleep.cpp $(OBJDIR)/moc-segment-still.cpp
	rm -f idle/aerial-idle idle/aerial-idle.moc idle/ext-idle-notify-v1-client.h idle/ext-idle-notify-v1-protocol.c
	rm -f locker/aerial-locker locker/aerial-locker.moc
	rm -f $(UNLOCK_OBJS) $(SUPERVISOR_OBJS) $(GUARD_OBJS) $(IDLE_OBJS) $(LOCKER_OBJS)
	rm -f emergency/aerial-lock-emergency emergency/ext-session-lock-v1-client.h emergency/ext-session-lock-v1-protocol.c $(EMERGENCY_OBJS)
	rm -f $(OBJDIR)/native-config $(OBJDIR)/native-config.tmp $(OBJDIR)/aerial-idle.service $(OBJDIR)/aerial-locker.service
	rm -f "$(OBJDIR)/aerial-lock" "$(OBJDIR)/aerial-lock-fetch"
	rm -f $(OBJDIR)/aerial.service $(OBJDIR)/org.aeriallock.Aerial1.service $(OBJDIR)/aerial-tray.service $(OBJDIR)/org.aeriallock.AerialSettings.service
	rm -f companion/aerial $(COMPANION_OBJS) $(OBJDIR)/local-config.o $(OBJDIR)/local-config.moc $(OBJDIR)/config-repository.moc $(OBJDIR)/service.moc $(OBJDIR)/companion_adaptor.cpp $(OBJDIR)/companion_adaptor.h $(OBJDIR)/moc_companion_adaptor.cpp
	rm -f companion/aerial-media-probe $(CONTENT_OBJS) $(PROBE_OBJS)
	rm -f cli/aerialctl $(CLI_OBJS) $(OBJDIR)/aerialctl.moc $(OBJDIR)/job-object.moc $(OBJDIR)/job_adaptor.cpp $(OBJDIR)/job_adaptor.h $(OBJDIR)/moc_job_adaptor.cpp $(OBJDIR)/companion_client.o $(OBJDIR)/companion_client.cpp $(OBJDIR)/companion_client.h $(OBJDIR)/moc_companion_client.cpp
	rm -f $(OBJDIR)/local-content.o $(OBJDIR)/local-content.moc
	rm -f $(OBJDIR)/companion-hint.o $(OBJDIR)/companion-client.moc
	rm -f $(addprefix $(OBJDIR)/,http-operation.moc manifest-store.moc local-probe.moc transfer.moc transfer-queue.moc policy-monitor.moc)
	@rmdir $(OBJDIR) 2>/dev/null || true

dev: DEBUG_DISMISS=1
dev: DEBUG_VERBOSE=1
dev: AUTH_HELPER=$(CURDIR)/native/aerial-lock-auth
dev: EMERGENCY_CLIENT=$(CURDIR)/emergency/aerial-lock-emergency
dev: MEDIA_PROBE=$(CURDIR)/companion/aerial-media-probe
dev: all
	bash Scripts/dev/run.sh
