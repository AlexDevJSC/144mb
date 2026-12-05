#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail

usage() {
    printf 'Uso: bash install.sh COMMIT [ruta/a/programa.exe]\n'
    printf 'Descarga el repositorio, prueba e instala el runtime en tu usuario.\n'
    printf 'Después puedes abrir cada EXE con ntnative-open. El argumento opcional lo abre al terminar.\n'
}

fail() {
    printf '%s\n' "$*" >&2
    exit 1
}

install_dxc() {
    local archive="$work/dxc.tar.gz" unpack="$work/dxc"
    local target="$candidate/lib/nt-native-linux/dxc"
    local url=https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.8.2505.1/linux_dxc_2025_07_14.x86_64.tar.gz
    local sha256=f2213da1fc99dc8778c8823078e16ba97c7f80f86a1d4520ab1adf4b462bc48c
    curl --fail --location --silent --show-error --retry 3 --proto '=https' --proto-redir '=https' \
        --output "$archive" "$url"
    printf '%s  %s\n' "$sha256" "$archive" | sha256sum --check --status
    mkdir -p -- "$unpack" "$target/lib"
    tar -xzf "$archive" -C "$unpack" ./lib/libdxcompiler.so ./lib/libdxil.so \
        ./LICENSE-MS.txt ./LICENSE-LLVM.txt
    install -m 0644 -- "$unpack/lib/libdxcompiler.so" "$unpack/lib/libdxil.so" "$target/lib/"
    install -m 0644 -- "$unpack/LICENSE-MS.txt" "$unpack/LICENSE-LLVM.txt" "$target/"
}

if [[ ${1-} == --help || ${1-} == -h ]]; then
    usage
    exit 0
fi
if (( $# < 1 || $# > 2 )) || [[ ! ${1-} =~ ^[0-9a-f]{40}$ ]]; then
    usage >&2
    exit 2
fi

revision=$1
executable=
if (( $# == 2 )); then
    [[ -f $2 && -r $2 ]] || fail "No puedo leer el ejecutable: $2"
    executable=$(realpath -e -- "$2")
fi
(( EUID != 0 )) || fail 'Ejecuta el instalador con tu usuario habitual.'
. /etc/os-release
[[ ${ID-} == fedora && $(uname -m) == x86_64 ]] ||
    fail 'Este instalador requiere Fedora x86-64.'

dependencies=(git gcc binutils make cmake patchelf pkgconf-pkg-config bubblewrap dejavu-sans-fonts tar gzip
              'pkgconfig(sdl3)' libX11-devel libXext-devel libXrandr-devel mesa-libGL-devel
              'pkgconfig(icu-uc)' mingw64-gcc mingw64-binutils
              /usr/bin/flock /usr/bin/curl /usr/bin/sha256sum
              'pkgconfig(sdl2)' 'pkgconfig(SDL2_image)' 'pkgconfig(cairo)' 'pkgconfig(libffi)'
              'pkgconfig(libcrypto)' 'pkgconfig(libvkd3d)' 'pkgconfig(libvkd3d-utils)' 'pkgconfig(vulkan)' 'pkgconfig(FAudio)'
              fluidsynth-libs libstdc++ mesa-vulkan-drivers fuse3 'pkgconfig(fuse3)' python3 python3-pyyaml libarchive openssl)
missing=()
for dependency in "${dependencies[@]}"; do
    if ! rpm -q --whatprovides "$dependency" >/dev/null 2>&1; then
        missing+=("$dependency")
    fi
done
if (( ${#missing[@]} > 0 )); then
    sudo dnf -y install "${missing[@]}"
fi

origin=https://github.com/AlexDevJSC/144mb.git
root="$HOME/.local/share/nt-native-linux"
bin="$HOME/.local/bin"
checkout="$root/source"
version="$root/versions/$revision"
commands=(nt-native-probe pe-isolated-run ntnative-open ntnative-deps ntnative-profile ntnative-session ntnative-library ntnative-environment ntnative-registry ntnative-provision nt-vulkan-probe pe-import-audit nt-fs-supervisor nt-dos83-fuse nt-dos83-landlock nt-dos83-mediator)

(
    mkdir -p -- "$root" "$bin"
    exec 9>"$root/install.lock"
    flock 9
    work=$(mktemp -d "$root/.install.XXXXXX")
    trap 'rm -rf -- "$work"' EXIT

    for name in "${commands[@]}"; do
        path="$bin/$name"
        if [[ -e $path || -L $path ]]; then
            [[ -L $path && $(readlink -- "$path") == "$root/current/bin/$name" ]] ||
                fail "Ya existe $path y pertenece a otra instalación."
        fi
    done

    source="$checkout"
    if [[ -e $checkout || -L $checkout ]]; then
        [[ ! -L $checkout && -d $checkout/.git &&
           $(git -C "$checkout" config --local --get remote.origin.url) == "$origin" ]] ||
            fail "La carpeta $checkout ya está ocupada."
        [[ -z $(git -C "$checkout" status --porcelain) ]] ||
            fail "Hay cambios locales en $checkout. Guárdalos antes de reinstalar."
    else
        source="$work/source"
        git clone --no-checkout "$origin" "$source"
    fi

    if ! git -C "$source" cat-file -e "$revision^{commit}" 2>/dev/null; then
        git -C "$source" fetch origin "$revision"
    fi
    git -C "$source" switch --detach "$revision"
    if [[ $source != "$checkout" ]]; then
        mv -T -- "$source" "$checkout"
    fi

    candidate="$version"
    if [[ ! -e $version && ! -L $version ]]; then
        build="build-fedora-$revision"
        provider="$checkout/$build/nt-sdl25"
        bash "$checkout/scripts/prepare-nt-sdl25.sh" "$provider"
        env -u LD_PRELOAD "LD_LIBRARY_PATH=$provider" "NTSDL25_PROVIDER_DIR=$provider" \
            SDL_VIDEODRIVER=offscreen SDL_FRAMEBUFFER_ACCELERATION=0 SDL_AUDIODRIVER=dummy \
            make -C "$checkout" -j2 BUILD_DIR="$build" all check check-pe-image check-desktop
        candidate="$work/payload"
        make -C "$checkout" BUILD_DIR="$build" DESTDIR="$candidate" PREFIX=/ BINDIR=/bin install
        private="$candidate/lib/nt-native-linux/sdl25"
        mkdir -p -- "$private"
        install -m 0755 "$provider/libSDL2-2.0.so.0" "$private/"
        install -m 0644 "$provider/LICENSE.txt" "$provider/provider.version" "$provider/provider.sha256" "$private/"
        # DT_NEEDED with literal $ORIGIN: no global library changes or fallback.
        needed='$ORIGIN/../lib/nt-native-linux/sdl25/libSDL2-2.0.so.0'
        for binary in "$candidate/bin/"*; do
            if readelf -h "$binary" >/dev/null 2>&1 &&
               patchelf --print-needed "$binary" | grep -Fxq libSDL2-2.0.so.0; then
                patchelf --replace-needed libSDL2-2.0.so.0 "$needed" "$binary"
            fi
        done
        install_dxc
    fi
    private="$candidate/lib/nt-native-linux/sdl25"
    (cd "$private" && sha256sum --check --status provider.sha256)
    needed='$ORIGIN/../lib/nt-native-linux/sdl25/libSDL2-2.0.so.0'
    patchelf --print-needed "$candidate/bin/pe-isolated-run" | grep -Fxq "$needed"
    loaded=$(env -u LD_LIBRARY_PATH -u LD_PRELOAD ldd "$candidate/bin/pe-isolated-run")
    printf "%s\n" "$loaded"
    count=$(printf "%s\n" "$loaded" | grep -c "libSDL2-2.0.so.0")
    [[ $count == 1 ]] || fail "Se han cargado varios proveedores SDL2."
    actual=$(printf "%s\n" "$loaded" | awk '$1 ~ /libSDL2-2\.0\.so\.0$/ {if ($2 == "=>") print $3; else print $1}')
    [[ -n $actual && $(realpath -e "$actual") == $(realpath -e "$private/libSDL2-2.0.so.0") ]] || fail "Proveedor privado SDL incorrecto."
    echo "NTSDL25 user-install provider PASS"
    "$candidate/bin/nt-native-probe"
    env -u LD_LIBRARY_PATH -u LD_PRELOAD "$candidate/bin/pe-isolated-run" --help >/dev/null 2>&1
    "$candidate/bin/ntnative-open" --help >/dev/null
    "$candidate/bin/ntnative-deps" --help >/dev/null
    "$candidate/bin/ntnative-profile" --help >/dev/null
    "$candidate/bin/ntnative-session" --help >/dev/null
    "$candidate/bin/ntnative-library" --help >/dev/null
    "$candidate/bin/ntnative-environment" --help >/dev/null
    "$candidate/bin/ntnative-registry" --help >/dev/null
    "$candidate/bin/ntnative-provision" --help >/dev/null
    test -r "$candidate/lib/nt-native-linux/dxc/lib/libdxcompiler.so"
    if [[ $candidate != "$version" ]]; then
        mkdir -p -- "$root/versions"
        mv -T -- "$candidate" "$version"
    fi

    for name in "${commands[@]}"; do
        path="$bin/$name"
        if [[ ! -L $path ]]; then
            ln -sT -- "$root/current/bin/$name" "$path"
        fi
    done
    ln -s -- "$version" "$work/current"
    mv -Tf -- "$work/current" "$root/current"
)

printf 'Instalación lista (%s).\n' "$revision"
printf 'Código fuente en %s\n' "$checkout"
printf 'Lanzador en %s\n' "$bin/ntnative-open"

if [[ -n $executable ]]; then
    exec "$version/bin/ntnative-open" -- "$executable"
fi
