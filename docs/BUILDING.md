# Building DaliNira Browser

DaliNira uses Mozilla Gecko as its sole browser engine. The native interface
uses Qt Widgets; the dedicated Gecko host runs in a separate sandboxed process.

## Dependencies

The application requires CMake 3.20+, a C++20 compiler, Ninja, pkg-config,
Python 3, Node.js, SQLite3, OpenSSL, libpsl, xcb and xcb-res. `curl` and `zstd`
download and unpack the Gecko runtime. Required Qt 6.4+
modules are Core, Gui, Widgets, PrintSupport, Network, Svg, Concurrent, DBus and
Qml. Qml evaluates PAC scripts inside the restricted `dalinira-pac-sandbox`
helper; it is not a browser engine. libsecret is detected optionally for the
credential vault's device keyring.

Media conversion/download features can use ffmpeg and yt-dlp. Pulse requires
an available system audio capture service. Keep the dedicated Gecko runtime's
own media, graphics and sandbox libraries available.

Native Wayland support also needs Qt 6.5+ with Qt Wayland Compositor,
wayland-server 1.26+, wayland-protocols and xkbcommon. Ubuntu 24.04 and Debian 12
are too old for it; build with X11 only there, as shown below.

Ubuntu 24.04 and Debian 12:

```bash
sudo apt install build-essential bubblewrap ca-certificates cmake curl ffmpeg git \
  ninja-build nodejs python3 zstd libsqlite3-dev libssl-dev libpsl-dev libxcb1-dev \
  libxcb-res0-dev libxcb-shape0-dev pkg-config qt6-base-dev qt6-image-formats-plugins \
  qt6-svg-dev qt6-declarative-dev libglib2.0-dev libpipewire-0.3-dev dbus
```

For Fedora and Arch Linux, the package names are in the "Install ... build
dependencies" steps of [ci.yml](../.github/workflows/ci.yml).

## Standard application build

Use the single application build directory `build/`:

```bash
./scripts/build-dalinira.sh
```

On a fresh checkout, the script first downloads the Gecko runtime (see
[Gecko runtime](#gecko-runtime)). Later builds keep the runtime path that is
already configured. The script builds `build/dalinira-browser` without starting
it. `DALINIRA_BUILD_JOBS` accepts 1, 2 or 3 (default 2).

If CMake stops because Qt 6.5 or wayland-server 1.26 is missing, build with X11
only:

```bash
DALINIRA_NATIVE_WAYLAND=0 ./scripts/build-dalinira.sh
```

Use the same setting for later builds, because the script turns Wayland support
on by default.

Equivalent CMake commands, which need the runtime path:

```bash
export DALINIRA_GECKO_DEVELOPMENT_RUNTIME="$(scripts/fetch-gecko-runtime.sh)"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DDALINIRA_GECKO_DEVELOPMENT_RUNTIME="$DALINIRA_GECKO_DEVELOPMENT_RUNTIME"
cmake --build build --target dalinira-browser --parallel 2
```

### Gecko runtime

DaliNira runs its own Gecko build, not a system Firefox. You do not have to
build Gecko yourself: `scripts/fetch-gecko-runtime.sh` downloads the runtime
pinned in `packaging/gecko-runtime.pin` (about 80 MB), checks its SHA-256,
unpacks it and prints its directory. `build-dalinira.sh` runs it for you when no
runtime is configured.

The runtime is stored outside the checkout and downloaded only once:

```text
${XDG_CACHE_HOME:-~/.cache}/dalinira/gecko-runtime/<sha256>/runtime
```

If you already have the archive, for example on a USB drive, use it instead of
downloading. It must be the exact pinned file:

```bash
scripts/fetch-gecko-runtime.sh --archive /path/to/dalinira-gecko-runtime.tar.zst
```

To build with a different runtime, set its absolute path before the build:

```bash
export DALINIRA_GECKO_DEVELOPMENT_RUNTIME=/absolute/path/to/gecko/runtime
./scripts/build-dalinira.sh
```

Check the runtime after the build, without starting the engine:

```bash
./build/dalinira-browser --check-gecko-runtime
```

The runtime must pass `GeckoRuntime::validate`: trusted paths, dedicated
Nightly build, compatible version, required host files and update policy.
A system Firefox installation is not an automatic substitute. Never weaken
these checks or disable the Gecko sandbox to make a runtime start.

`npm start` builds and starts Gecko with the development configuration used by
`scripts/dev-linux.sh`. `DALINIRA_DEV_DRY_RUN=1 npm start` prints its plan and
starts nothing. Display support is checked by the Gecko backend; do not force
an unsupported display or replace the display guard.

## Tests

```bash
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure \
  -R '^browser-gecko-(host-package-no-test-hooks|navigation-confirmation-unit|audio-boundary-unit)$'
ctest --test-dir build --output-on-failure -R '^browser-engine-settings-scope$'
```

Sixteen application integration targets reuse `dalinira-browser-test-objects`.
Each compiles its own driver and links the shared application objects and their
libraries. Generated resources, DALI modules and privacy snapshots remain build
dependencies. Assertions stay enabled in test drivers even in Release builds.

CTest fixtures give tests private HOME/XDG directories and verify that user data
has not changed. Keep the Landlock/namespace isolation and health guards intact.
Do not start GUI, real-engine or external-site tests without authorization.
Existing historical STOP states must be reviewed through the existing workflow;
they must never be cleared simply to run a test.

Real-host diagnostics require an explicit test-hook build
(`-DDALINIRA_GECKO_TEST_HOOKS=ON`). Such builds deliberately refuse installation
and packaging. Prepare and run authorized GUI tests through
`scripts/safe-gui-test.sh --build-dir build` with the existing containment,
monitoring and network restrictions.

## Staged Gecko-only packaging

Supply an explicitly reviewed dedicated runtime. Test hooks must be off:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DDALINIRA_GECKO_TEST_HOOKS=OFF \
  -DDALINIRA_GECKO_RUNTIME_PACKAGE=/absolute/path/to/reviewed/gecko/runtime
cmake --build build --target dalinira-browser --parallel 2
DESTDIR="$PWD/build/package-stage" cmake --install build --prefix /usr
packaging/linux/validate-installed-package.sh --version 9.1.6 \
  --root "$PWD/build/package-stage" --no-start
```

This stages files only under `build/package-stage`; it does not replace the
installed application. Validation checks layout, libraries, version, runtime
trust/version/policy and the absence of diagnostic hooks without starting an
engine or GUI, but does not establish production provenance. The local Nightly
runtime is experimental and ineligible for production. Distribution packaging
requires the reviewed evidence described in the [Gecko runtime release plan](research/gecko/GECKO-RUNTIME-RELEASE-PLAN.md).
Real media, privacy and presentation behavior still requires authorized runtime tests.
