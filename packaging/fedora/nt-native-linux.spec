Name:           nt-native-linux
Version:        0.1.0
Release:        1%{?dist}
Summary:        Experimental NT and PE32+ compatibility runtime for Linux
License:        MIT
Source0:        %{name}-%{version}.tar.gz
ExclusiveArch:  x86_64
Requires:       bubblewrap
Requires:       fuse3
Requires:       python3
Requires:       python3-pyyaml
Requires:       fluidsynth-libs
Requires:       libarchive
Recommends:     msitools

BuildRequires:  binutils
BuildRequires:  gcc
BuildRequires:  python3
BuildRequires:  python3-pyyaml
BuildRequires:  make
BuildRequires:  pkgconfig(sdl2)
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
%autosetup

%build
%set_build_flags
%make_build

%install
%make_install PREFIX=%{_prefix} BINDIR=%{_bindir}

%check
%make_build check check-pe-image check-audio-required check-pe-preflight check-pe-lstrcmp check-pe-x3daudio

%files
%license LICENSE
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
