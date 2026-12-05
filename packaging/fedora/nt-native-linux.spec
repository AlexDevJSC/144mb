Name:           nt-native-linux
Version:        0.1.0
Release:        2%{?dist}
Summary:        Experimental NT and PE32+ compatibility runtime for Linux
License:        MIT AND Zlib
Source0:        %{name}-%{version}.tar.gz
# Source1 prepared by scripts/fetch-nt-sdl25-source.sh from the pinned commit.
Source1:        sdl2-compat-e4df8a55f20da762290a78c2bbe8f8d89d01486a.tar.gz
%global nt_sdl25_dir %{_libdir}/ntnative/sdl25
# Do not advertise a private compatibility library as a system SDL provider.
%global __provides_exclude_from ^%{nt_sdl25_dir}/.*$
ExclusiveArch:  x86_64
Requires:       bubblewrap
Requires:       fuse3
Requires:       python3
Requires:       python3-pyyaml
Requires:       fluidsynth-libs
Requires:       libarchive
Requires:       libSDL3.so.0()(64bit)
Recommends:     msitools

BuildRequires:  binutils
BuildRequires:  gcc
BuildRequires:  python3
BuildRequires:  python3-pyyaml
BuildRequires:  make
BuildRequires:  pkgconfig(sdl2)
BuildRequires:  pkgconfig(sdl3) >= 3.2.12
BuildRequires:  cmake
BuildRequires:  patchelf
BuildRequires:  libX11-devel
BuildRequires:  libXext-devel
BuildRequires:  libXrandr-devel
BuildRequires:  mesa-libGL-devel
BuildRequires:  pkgconfig(SDL2_image)
BuildRequires:  pkgconfig(cairo)
BuildRequires:  pkgconfig(libffi)
BuildRequires:  pkgconfig(libcrypto)
BuildRequires:  pkgconfig(icu-uc)
BuildRequires:  pkgconfig(fuse3)
BuildRequires:  pkgconfig(libvkd3d)
BuildRequires:  pkgconfig(libvkd3d-utils)
BuildRequires:  pkgconfig(vulkan)
BuildRequires:  pkgconfig(FAudio)
BuildRequires:  fluidsynth-libs
BuildRequires:  libarchive
BuildRequires:  openssl
BuildRequires:  dejavu-sans-fonts
BuildRequires:  mingw64-gcc
BuildRequires:  mingw64-binutils

%description
Experimental NT/Win32 compatibility runtime with a timing probe and a
PE32+ loader launched through Bubblewrap. PE application support is
incomplete and must not be represented as general Windows compatibility.

%prep
%autosetup -a 1
python3 scripts/patch-nt-sdl25.py sdl2-compat

%build
%set_build_flags
cmake -S sdl2-compat -B build-nt-sdl25 -DCMAKE_BUILD_TYPE=Release \
    -DSDL2COMPAT_TESTS=OFF -DSDL2COMPAT_INSTALL=OFF -DCMAKE_SKIP_RPATH=ON
cmake --build build-nt-sdl25 --target SDL2 --parallel 2
test -f build-nt-sdl25/libSDL2-2.0.so.0
%make_build

%install
%make_install PREFIX=%{_prefix} BINDIR=%{_bindir}
install -D -m 0755 build-nt-sdl25/libSDL2-2.0.so.0 \
    %{buildroot}%{nt_sdl25_dir}/libSDL2-2.0.so.0
# Bind only NT package executables to an absolute, package-owned library.
# No environment override or fallback to the system SDL2 inside /runner.
for binary in %{buildroot}%{_bindir}/*; do
    if readelf -h "$binary" >/dev/null 2>&1 && \
       patchelf --print-needed "$binary" | grep -Fxq 'libSDL2-2.0.so.0'; then
        patchelf --replace-needed libSDL2-2.0.so.0 \
            %{nt_sdl25_dir}/libSDL2-2.0.so.0 "$binary"
    fi
done
patchelf --print-needed %{buildroot}%{_bindir}/pe-isolated-run | \
    grep -Fx %{nt_sdl25_dir}/libSDL2-2.0.so.0

%check
# Use the same compiled provider for uninstalled test executables. It is
# private to this process tree; system SDL remains untouched.
unset LD_PRELOAD
export LD_LIBRARY_PATH="$PWD/build-nt-sdl25"
export SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 SDL_AUDIODRIVER=dummy
%make_build check check-pe-image check-audio-required check-pe-preflight check-pe-lstrcmp check-pe-x3daudio
%make_build check-desktop
ldd build/sdl-wheel-abi-test | grep -F "$PWD/build-nt-sdl25/libSDL2-2.0.so.0"

%files
%license LICENSE sdl2-compat/LICENSE.txt
%doc docs/m754-fedora-sdl25.md
%dir %{_libdir}/ntnative
%dir %{nt_sdl25_dir}
%{nt_sdl25_dir}/libSDL2-2.0.so.0
%doc README.md docs/model7-modular-direct.md docs/model6-native-direct.md docs/architecture.md docs/validation.md docs/isolated-loader.md docs/vulkan-d3d12.md docs/squadron-compatibility.md docs/kernel-user.md docs/upstream-23-umu-launcher.md docs/upstream-22-winetricks.md docs/upstream-21-bottles.md docs/nt-environment-provisioning.md docs/provider-architecture.md docs/provider-roadmap.md
%{_bindir}/nt-native-probe
%{_bindir}/pe-isolated-run
%{_bindir}/ntnative-open
%{_bindir}/ntnative-deps
%{_bindir}/ntnative-profile
%{_bindir}/ntnative-session
%{_bindir}/ntnative-library
%{_bindir}/ntnative-environment
%{_bindir}/ntnative-registry
%{_bindir}/ntnative-provision
%{_bindir}/nt-vulkan-probe
%{_bindir}/pe-import-audit
%{_bindir}/nt-dos83-mediator
%{_bindir}/nt-dos83-fuse
%{_bindir}/nt-dos83-landlock
%{_bindir}/nt-fs-supervisor
%{_bindir}/nt-object-broker

%changelog
* Mon Nov 09 2026 nt-native-linux contributors - 0.1.0-1
- Package the experimental native counter probe.
