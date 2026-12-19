#!/bin/sh
# Demi installer — builds the toolchain from source and installs it into
# your home directory, the way rustup does.
#
#   curl -fsSL https://raw.githubusercontent.com/bobrossrtx/demi/main/install.sh | sh
#
# The default install is user-local (no root required):
#   ~/.local/bin/demi              the toolchain binary (VM + assembler + compiler)
#   ~/.local/bin/demi-engine       alias for demi
#   ~/.local/include/demi/         C/C++ embedding headers
#   ~/.local/lib/demi*             shared/static libraries (embedding)
#   ~/.local/lib/demi/libraries/   Demi standard library (#include <stdlib.*>)
#   ~/.local/share/demi/           the source checkout used for future updates
#
# Re-run the same command to update to the latest version.
#
# Options:
#   --version TAG     install a specific tag or branch (default: newest tag)
#   --prefix DIR      install root                     (default ~/.local)
#   --dir DIR         source checkout location         (default ~/.local/share/demi)
#   --headless        build without X11 (gfx device degrades to a stub)
#   --no-modify-path  do not touch shell profile files
#   --repo URL        clone from URL instead of the upstream repository
#   -h, --help        show this help

set -eu

REPO="${DEMI_REPO_URL:-https://github.com/bobrossrtx/demi}"
REPO_NAME="bobrossrtx/demi"
VERSION=""
PREFIX="${DEMI_INSTALL_PREFIX:-$HOME/.local}"
INSTALL_DIR="${DEMI_INSTALL_DIR:-$HOME/.local/share/demi}"
MODIFY_PATH=1
HEADLESS="${DEMI_NO_X11:+1}"

help() {
    sed -n '2,26p' <<'EOF'
Demi installer — builds the toolchain from source and installs it into
your home directory, the way rustup does.

  curl -fsSL https://raw.githubusercontent.com/bobrossrtx/demi/main/install.sh | sh

Options:
  --version TAG     install a specific tag or branch (default: newest tag)
  --prefix DIR      install root                     (default ~/.local)
  --dir DIR         source checkout location         (default ~/.local/share/demi)
  --headless        build without X11 (gfx device degrades to a stub)
  --no-modify-path  do not touch shell profile files
  --repo URL        clone from URL instead of the upstream repository
  -h, --help        show this help
EOF
}

while [ $# -gt 0 ]; do
    case "$1" in
        --version)        VERSION="$2"; shift 2 ;;
        --prefix)         PREFIX="$2"; shift 2 ;;
        --dir)            INSTALL_DIR="$2"; shift 2 ;;
        --repo)           REPO="$2"; shift 2 ;;
        --headless)       HEADLESS=1; shift ;;
        --no-modify-path) MODIFY_PATH=0; shift ;;
        -h|--help)        help; exit 0 ;;
        *) echo "install.sh: unknown option: $1 (see --help)" >&2; exit 1 ;;
    esac
done

say()  { printf '\033[1;36m%s\033[0m\n' "$*"; }
warn() { printf '\033[1;33m%s\033[0m\n' "$*" >&2; }
die()  { printf '\033[1;31m%s\033[0m\n' "$*" >&2; exit 1; }

# ── Platform gate ───────────────────────────────────────────────────────────
UNAME_S="$(uname -s)"
case "$UNAME_S" in
    Linux) ;;
    *MINGW*|*MSYS*|*CYGWIN*)
        # POSIX sh is available (Git Bash/MSYS) but the build needs the
        # MSYS2 toolchain; the PowerShell installer handles that host.
        die "Windows detected: use the PowerShell installer instead:
  irm https://raw.githubusercontent.com/$REPO_NAME/main/install.ps1 | iex"
        ;;
    *) die "Demi currently supports Linux only (detected: $UNAME_S)." ;;
esac
case "$(uname -m)" in
    x86_64|amd64) ;;
    *) die "Demi currently supports x86-64 only (detected: $(uname -m))." ;;
esac

nproc_available() {
    if command -v nproc >/dev/null 2>&1; then nproc
    elif command -v sysctl >/dev/null 2>&1; then sysctl -n hw.ncpu 2>/dev/null || echo 2
    else echo 2; fi
}

# ── Dependency check ────────────────────────────────────────────────────────
missing=""
for tool in git g++ make; do
    command -v "$tool" >/dev/null 2>&1 || missing="$missing $tool"
done

if [ -z "$HEADLESS" ] && [ ! -f /usr/include/X11/Xlib.h ] \
    && ! { command -v pkg-config >/dev/null 2>&1 && pkg-config --exists x11; }; then
    missing="$missing libx11-dev"
fi

if [ -n "$missing" ]; then
    warn "Missing required packages:$missing"
    # Try a non-interactive install only when passwordless sudo is available
    # (curl | sh has no tty for a sudo password prompt).
    if command -v apt-get >/dev/null 2>&1 && sudo -n true 2>/dev/null; then
        say "Installing missing packages via apt (passwordless sudo)..."
        sudo -n apt-get -qq update
        sudo -n apt-get -qq install -y build-essential pkg-config libx11-dev
    else
        cat >&2 <<'EOF'
Install them with your package manager, then re-run this script:
  Debian/Ubuntu: sudo apt install build-essential pkg-config libx11-dev
  Fedora:        sudo dnf install gcc-c++ make pkgconf-pkg-config libX11-devel
  Arch:          sudo pacman -S base-devel pkgconf libx11

Or skip X11 entirely (gfx device becomes a stub) with:
  curl -fsSL https://raw.githubusercontent.com/bobrossrtx/demi/main/install.sh | sh -s -- --headless
EOF
        exit 1
    fi
fi

# ── Pick a version ──────────────────────────────────────────────────────────
if [ -z "$VERSION" ]; then
    say "Finding the latest release tag..."
    VERSION=$(git ls-remote --tags --refs "$REPO" 'v*' \
        | sed 's|.*refs/tags/||' | sort -V | tail -1)
    if [ -z "$VERSION" ]; then
        warn "No release tags found; falling back to the default branch."
        VERSION="main"
    fi
fi
say "Installing Demi $VERSION"

# ── Fetch the source ────────────────────────────────────────────────────────
if [ -d "$INSTALL_DIR/.git" ]; then
    say "Updating existing checkout at $INSTALL_DIR..."
    git -C "$INSTALL_DIR" fetch --tags --force --depth 1 origin
    # Resolve the exact commit through unambiguous full ref paths (a tag and
    # branch can share a name; short names would warn and pick arbitrarily),
    # then detach -- the install dir is managed by this script, so a detached
    # checkout at the exact revision is the correct state.
    REV=$(git -C "$INSTALL_DIR" rev-parse --verify --quiet "refs/tags/$VERSION^{commit}" \
        || git -C "$INSTALL_DIR" rev-parse --verify --quiet "refs/heads/$VERSION" \
        || git -C "$INSTALL_DIR" rev-parse --verify --quiet "refs/remotes/origin/$VERSION" \
        || die "version '$VERSION' not found in $REPO")
    git -C "$INSTALL_DIR" checkout --force --detach -q "$REV"
else
    say "Cloning Demi into $INSTALL_DIR..."
    mkdir -p "$(dirname "$INSTALL_DIR")"
    case "$VERSION" in
        main|master) git clone --depth 1 "$REPO" "$INSTALL_DIR" ;;
        *)           git clone --depth 1 --branch "$VERSION" "$REPO" "$INSTALL_DIR" ;;
    esac
fi

# ── Build ───────────────────────────────────────────────────────────────────
cd "$INSTALL_DIR"

# Fetches extern/fmt on first build; also a last-mile dependency check.
make prereqs

say "Building (release, $(nproc_available) jobs) — this takes a few minutes..."
if [ -n "$HEADLESS" ]; then
    make DEMI_NO_X11=1 release -j"$(nproc_available)"
else
    make release -j"$(nproc_available)"
fi

# ── Install ─────────────────────────────────────────────────────────────────
say "Installing to $PREFIX (stdlib to ~/.local/lib/demi/libraries)..."
make BUILD_TYPE=release install install-libs install-stdlib PREFIX="$PREFIX"

# ── PATH ────────────────────────────────────────────────────────────────────
if [ "$MODIFY_PATH" -eq 1 ] && ! echo ":$PATH:" | grep -q ":$PREFIX/bin:"; then
    say "Adding $PREFIX/bin to PATH in your shell profile..."
    for rc in "$HOME/.profile" "$HOME/.bashrc" "$HOME/.zshrc"; do
        if [ -f "$rc" ] && ! grep -q "$PREFIX/bin" "$rc" 2>/dev/null; then
            printf '\n# added by the Demi installer\nexport PATH="%s:$PATH"\n' "$PREFIX/bin" >> "$rc"
        fi
    done
    warn "Open a new shell (or: export PATH=\"$PREFIX/bin:\$PATH\") to use demi."
fi

# ── Verify ──────────────────────────────────────────────────────────────────
"$PREFIX/bin/demi" --version

echo ""
say "Demi $VERSION installed successfully."
echo "  Try it:   demi -A $PREFIX/share/demi/examples/x64/basic/hello_world.asm"
echo "  Docs:     https://github.com/$REPO_NAME"
echo "  Update:   re-run this installer"
echo "  Uninstall: make -C $INSTALL_DIR BUILD_TYPE=release uninstall PREFIX=$PREFIX"
