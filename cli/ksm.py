from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import time
import urllib.error
import urllib.request
from functools import lru_cache
from pathlib import Path

try:
    from cli.dev_watcher import changed_files, collect_snapshot
    from cli.kasumi_config import ConfigError, KasumiConfig, load_config
    from cli.version_metadata import (
        check_versions,
        read_version,
        sync_versions,
    )
except ModuleNotFoundError:
    from dev_watcher import changed_files, collect_snapshot
    from kasumi_config import ConfigError, KasumiConfig, load_config
    from version_metadata import check_versions, read_version, sync_versions


ROOT = Path(__file__).resolve().parents[1]
PLATFORMS = ("windows", "android")
TARGETS = ("sdk", "example", "all")
CONFIG_FILE = ROOT / "kasumi.config.json"
PROTOCOL_COMMANDS_FILE = ROOT / "protocol" / "commands.json"
DEV_PORT = 5173
DEV_WATCH_INTERVAL_SECONDS = 0.4
DEV_WATCH_DEBOUNCE_SECONDS = 0.4
SHOWCASE_DIR = ROOT / "examples" / "showcase"
WINDOWS_SDK_BUILD_ROOT = ROOT / "windows" / "build"
WINDOWS_EXAMPLE_DIR = ROOT / "windows" / "examples" / "win32-host"
ANDROID_LOCAL_REPO = ROOT / "android" / "kasumi" / "build" / "repo"
ANDROID_SDK_PACKAGE_DIR = ROOT / "android" / "build" / "packages"
ANDROID_EXAMPLE_PACKAGE_DIR = ROOT / "examples" / "android-host" / "build" / "packages"
RELEASE_ROOT = ROOT / ".ksm" / "release"
WINDOWS_VCPKG_STATIC_TRIPLET = "x64-windows-static-md"
WINDOWS_VCPKG_SHARED_TRIPLET = "x64-windows"


def run(
    command: list[str],
    cwd: Path = ROOT,
    env: dict[str, str] | None = None,
) -> None:
    executable = shutil.which(command[0]) or command[0]
    subprocess.run(
        [executable, *command[1:]],
        cwd=cwd,
        check=True,
        env=env,
    )


def windows_build_environment() -> dict[str, str]:
    environment = os.environ.copy()
    environment.setdefault("VSLANG", "1033")
    return environment


def codegen() -> None:
    run([sys.executable, str(ROOT / "tools" / "codegen.py")])


def manage_version(action: str) -> None:
    if action == "show":
        print(read_version(ROOT))
        return
    if action == "sync":
        changed = sync_versions(ROOT)
        if not changed:
            print("Version metadata is already synchronized.")
            return
        print("Synchronized version metadata:")
        for path in changed:
            print(f"  {path}")
        return
    mismatches = check_versions(ROOT)
    if not mismatches:
        print(f"Version metadata matches {read_version(ROOT)}.")
        return
    version = read_version(ROOT)
    for name, value in mismatches.items():
        print(f"{name}: expected {version}, found {value}", file=sys.stderr)
    raise SystemExit(1)


def validate_protocol() -> None:
    run([sys.executable, str(ROOT / "tools" / "validate_protocol.py")])


def resolve_config_path(value: str) -> Path:
    path = Path(value)
    return path if path.is_absolute() else ROOT / path


def resolve_project_icon(
    project_root: Path,
    relative_path: str | None,
    extension: str,
    label: str,
) -> Path | None:
    if not relative_path:
        return None
    root = project_root.resolve()
    candidate = (root / relative_path).resolve()
    try:
        candidate.relative_to(root)
    except ValueError as error:
        raise ConfigError(f"{label} must stay inside the project.") from error
    if candidate.suffix.lower() != extension:
        raise ConfigError(f"{label} must use the {extension} extension.")
    if not candidate.is_file():
        raise ConfigError(f"{label} does not exist: {relative_path}")
    return candidate


@lru_cache(maxsize=1)
def protocol_command_platforms() -> dict[str, frozenset[str]]:
    payload = json.loads(PROTOCOL_COMMANDS_FILE.read_text(encoding="utf-8"))
    commands = payload.get("commands")
    if not isinstance(commands, dict):
        raise RuntimeError("protocol/commands.json has no commands object.")
    result: dict[str, frozenset[str]] = {}
    for name, command in commands.items():
        platforms = command.get("platforms") if isinstance(command, dict) else None
        if not isinstance(name, str) or not isinstance(platforms, list):
            raise RuntimeError("protocol/commands.json contains an invalid command.")
        result[name] = frozenset(
            platform for platform in platforms if isinstance(platform, str)
        )
    return result


def validate_app_config(config: KasumiConfig) -> None:
    command_platforms = protocol_command_platforms()
    required = {"ping", "capabilities.query"}
    for platform in PLATFORMS:
        platform_config = getattr(config, platform)
        commands = set(platform_config.commands)
        missing_core = sorted(required - commands)
        if missing_core:
            names = ", ".join(missing_core)
            raise ConfigError(
                f"{platform}.commands must include core commands: {names}."
            )
        for command in platform_config.commands:
            platforms = command_platforms.get(command)
            if platforms is None:
                raise ConfigError(
                    f"{platform}.commands contains an unknown command: {command}."
                )
            if platform not in platforms:
                raise ConfigError(
                    f"{platform}.commands contains a command that is not "
                    f"available on {platform}: {command}."
                )


def read_app_config(path: Path) -> KasumiConfig:
    config = load_config(path)
    validate_app_config(config)
    return config


def android_sdk_version() -> str:
    return read_version(ROOT)


def frontend_checks(include_contract: bool = False) -> None:
    validate_protocol()
    codegen()
    run(["pnpm", "run", "typecheck"])
    if include_contract:
        run(["pnpm", "run", "test:contract"])


def resolve_platforms(platform: str) -> tuple[str, ...]:
    return PLATFORMS if platform == "all" else (platform,)


def resolve_platform_selection(args: argparse.Namespace) -> tuple[str, ...]:
    selected: set[str] = set()
    if args.platform:
        selected.update(resolve_platforms(args.platform))
    if args.windows:
        selected.add("windows")
    if args.android:
        selected.add("android")
    if args.all_platforms:
        selected.update(PLATFORMS)
    if not selected:
        selected.update(resolve_platforms(args.platform_default))
    return tuple(platform for platform in PLATFORMS if platform in selected)


def resolve_targets(target: str) -> tuple[str, ...]:
    return TARGETS[:-1] if target == "all" else (target,)


def android_gradle(project: Path) -> tuple[list[str], Path]:
    configured = os.environ.get("GRADLE")
    if configured:
        return [configured], project
    wrapper = project / ("gradlew.bat" if os.name == "nt" else "gradlew")
    if wrapper.is_file():
        if os.name == "nt":
            return [str(wrapper)], project
        return ["sh", str(wrapper)], project
    executable = shutil.which("gradle")
    if executable is not None:
        return [executable], project
    raise RuntimeError("gradle is required for Android tasks.")


def java_major_version(home: Path) -> int | None:
    release = home / "release"
    if not release.is_file():
        return None
    for line in release.read_text(encoding="utf-8").splitlines():
        if not line.startswith("JAVA_VERSION="):
            continue
        version = line.partition("=")[2].strip().strip('"')
        major = version.split(".", 1)[0]
        return int(major) if major.isdigit() else None
    return None


def select_android_java_home() -> Path | None:
    configured = os.environ.get("KASUMI_JAVA_HOME")
    if configured and Path(configured).is_dir():
        return Path(configured)

    current = os.environ.get("JAVA_HOME")
    if current:
        current_home = Path(current)
        major = java_major_version(current_home)
        if current_home.is_dir() and major is not None and 17 <= major <= 21:
            return current_home

    candidates: list[Path] = []
    if current:
        candidates.extend(Path(current).parent.glob("jdk-21*"))
    candidates.extend(
        [
            *Path(os.environ.get("ProgramFiles", "")).glob(
                "Eclipse Adoptium/jdk-21*"
            ),
            *Path(os.environ.get("ProgramFiles", "")).glob("Java/jdk-21*"),
            Path(os.environ.get("ProgramFiles", ""))
            / "Android"
            / "Android Studio"
            / "jbr",
        ]
    )
    for candidate in candidates:
        if candidate.is_dir() and java_major_version(candidate) is not None:
            return candidate
    return None


def android_gradle_environment() -> dict[str, str]:
    environment = os.environ.copy()
    gradle_home = ROOT / ".tmp" / "gradle-home"
    gradle_home.mkdir(parents=True, exist_ok=True)
    environment.setdefault("GRADLE_USER_HOME", str(gradle_home))
    java_home = select_android_java_home()
    if java_home:
        environment["JAVA_HOME"] = str(java_home)
        java_bin = str(java_home / "bin")
        environment["PATH"] = java_bin + os.pathsep + environment.get("PATH", "")
    if os.name != "nt" or "JAVA_TOOL_OPTIONS" in environment:
        return environment
    socket_dir = ROOT / ".tmp" / "afunix"
    socket_dir.mkdir(parents=True, exist_ok=True)
    environment["JAVA_TOOL_OPTIONS"] = (
        f"-Djdk.net.unixdomain.tmpdir={socket_dir.resolve()}"
    )
    return environment


@lru_cache(maxsize=1)
def cmake_bin_directory() -> Path | None:
    executable = shutil.which("cmake")
    if executable:
        return Path(executable).resolve().parent

    vswhere_candidates = [
        Path(os.environ.get("ProgramFiles(x86)", ""))
        / "Microsoft Visual Studio"
        / "Installer"
        / "vswhere.exe",
        Path(os.environ.get("ProgramFiles", ""))
        / "Microsoft Visual Studio"
        / "Installer"
        / "vswhere.exe",
    ]
    for vswhere in vswhere_candidates:
        if not vswhere.is_file():
            continue
        result = subprocess.run(
            [
                str(vswhere),
                "-latest",
                "-products",
                "*",
                "-property",
                "installationPath",
            ],
            capture_output=True,
            check=False,
            text=True,
        )
        for line in result.stdout.splitlines():
            installation = Path(line.strip())
            candidate = (
                installation
                / "Common7"
                / "IDE"
                / "CommonExtensions"
                / "Microsoft"
                / "CMake"
                / "CMake"
                / "bin"
            )
            if (candidate / "cmake.exe").is_file():
                return candidate

    standalone = Path(os.environ.get("ProgramFiles", "")) / "CMake" / "bin"
    if (standalone / "cmake.exe").is_file():
        return standalone
    return None


def cmake_tool(name: str) -> str:
    override = os.environ.get(f"{name.upper()}_COMMAND")
    if override:
        return override
    executable_name = f"{name}.exe" if os.name == "nt" else name
    directory = cmake_bin_directory()
    if directory:
        candidate = directory / executable_name
        if candidate.is_file():
            return str(candidate)
    executable = shutil.which(name)
    if executable:
        return executable
    raise RuntimeError(f"{name} is required for Windows builds.")


def resolve_vcpkg_toolchain() -> Path | None:
    configured = os.environ.get("CMAKE_TOOLCHAIN_FILE")
    if configured:
        return Path(configured)

    roots = [
        os.environ.get("VCPKG_ROOT"),
        str(ROOT / ".tmp" / "vcpkg"),
    ]
    for root in roots:
        if not root:
            continue
        candidate = (
            Path(root) / "scripts" / "buildsystems" / "vcpkg.cmake"
        )
        if candidate.is_file():
            return candidate
    return None


def cmake_toolchain_arguments(
    bundle_webview2_loader: bool,
    manifest_mode: bool = False,
    build_directory: Path | None = None,
) -> list[str]:
    arguments: list[str] = []
    toolchain = resolve_vcpkg_toolchain()
    has_cache = (
        build_directory is not None
        and (build_directory / "CMakeCache.txt").is_file()
    )
    if toolchain and not has_cache:
        arguments.append(f"-DCMAKE_TOOLCHAIN_FILE={toolchain}")
        arguments.append(
            f"-DVCPKG_MANIFEST_MODE={'ON' if manifest_mode else 'OFF'}"
        )

    configured_triplet = (
        os.environ.get("KASUMI_VCPKG_TRIPLET")
        or os.environ.get("VCPKG_TARGET_TRIPLET")
    )
    if toolchain or configured_triplet:
        triplet = configured_triplet or (
            WINDOWS_VCPKG_SHARED_TRIPLET
            if bundle_webview2_loader
            else WINDOWS_VCPKG_STATIC_TRIPLET
        )
        arguments.append(f"-DVCPKG_TARGET_TRIPLET={triplet}")

    installed_dir = os.environ.get("VCPKG_INSTALLED_DIR")
    if installed_dir:
        arguments.append(f"-DVCPKG_INSTALLED_DIR={installed_dir}")
    else:
        directory_name = (
            "vcpkg-installed-webview2-loader"
            if bundle_webview2_loader
            else "vcpkg-installed"
        )
        local_installed_dir = ROOT / ".tmp" / directory_name
        if toolchain:
            arguments.append(f"-DVCPKG_INSTALLED_DIR={local_installed_dir}")
    return arguments


def windows_sdk_build_directory(bundle_webview2_loader: bool) -> Path:
    name = "sdk-webview2-loader" if bundle_webview2_loader else "sdk"
    return WINDOWS_SDK_BUILD_ROOT / name


def windows_sdk_install_directory(bundle_webview2_loader: bool) -> Path:
    return windows_sdk_build_directory(bundle_webview2_loader) / "install"


def windows_example_build_directory(bundle_webview2_loader: bool) -> Path:
    name = "build-webview2-loader" if bundle_webview2_loader else "build"
    return WINDOWS_EXAMPLE_DIR / name


def build_windows_sdk(
    bundle_webview2_loader: bool = False,
    enable_smoke_test: bool = False,
) -> None:
    build_directory = windows_sdk_build_directory(bundle_webview2_loader)
    install_directory = windows_sdk_install_directory(bundle_webview2_loader)
    configure = [
        cmake_tool("cmake"),
        "-S",
        str(ROOT / "windows"),
        "-B",
        str(build_directory),
        "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_DEPENDS_USE_COMPILER=OFF",
        f"-DCMAKE_INSTALL_PREFIX={install_directory}",
        f"-DKASUMI_BUNDLE_WEBVIEW2_LOADER={'ON' if bundle_webview2_loader else 'OFF'}",
        f"-DKASUMI_ENABLE_SMOKE_TEST={'ON' if enable_smoke_test else 'OFF'}",
        *cmake_toolchain_arguments(
            bundle_webview2_loader,
            True,
            build_directory,
        ),
    ]
    environment = windows_build_environment()
    run(configure, env=environment)
    run(
        [
            cmake_tool("cmake"),
            "--build",
            str(build_directory),
            "--config",
            "Release",
            "--target",
            "install",
        ],
        env=environment,
    )


def build_windows_example(
    config: KasumiConfig,
    external_web: bool = False,
    bundle_webview2_loader: bool = False,
    multi_view: bool = False,
    stage_output: bool = False,
    enable_smoke_test: bool = False,
) -> None:
    build_windows_sdk(bundle_webview2_loader, enable_smoke_test)
    window_icon = resolve_project_icon(
        ROOT,
        (config.windows.icons or {}).get("window"),
        ".ico",
        "configuration.icons.window",
    )
    tray_icon = resolve_project_icon(
        ROOT,
        (config.windows.icons or {}).get("tray"),
        ".ico",
        "configuration.icons.tray",
    )
    build_directory = windows_example_build_directory(bundle_webview2_loader)
    install_directory = windows_sdk_install_directory(bundle_webview2_loader)
    configure = [
        cmake_tool("cmake"),
        "-S",
        str(WINDOWS_EXAMPLE_DIR),
        "-B",
        str(build_directory),
        "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_DEPENDS_USE_COMPILER=OFF",
        f"-DCMAKE_PREFIX_PATH={install_directory}",
        f"-DKASUMI_EXAMPLE_EXTERNAL_WEB={'ON' if external_web else 'OFF'}",
        f"-DKASUMI_EXAMPLE_MULTI_VIEW={'ON' if multi_view else 'OFF'}",
        f"-DKASUMI_BUNDLE_WEBVIEW2_LOADER={'ON' if bundle_webview2_loader else 'OFF'}",
        f"-DKASUMI_APP_PACKAGE_NAME={config.windows.package_name}",
        f"-DKASUMI_APP_VERSION={config.windows.version}",
        f"-DKASUMI_APP_COMMANDS={','.join(config.windows.commands)}",
        f"-DKASUMI_FRAMEWORK_PLUGINS="
        f"{','.join(config.windows.framework_plugins)}",
        f"-DKASUMI_APP_PLUGINS={','.join(config.windows.app_plugins)}",
        f"-DKASUMI_APP_PERMISSIONS={','.join(config.windows.permissions)}",
        f"-DKASUMI_SHELL_ALLOWED_ORIGINS="
        f"{','.join(config.windows.shell_allowed_origins)}",
        f"-DKASUMI_HTTP_ALLOWED_ORIGINS="
        f"{','.join(config.windows.http_allowed_origins)}",
        f"-DKASUMI_WINDOW_DECORATIONS={'ON' if config.windows.decorations else 'OFF'}",
        f"-DKASUMI_WINDOW_BACKGROUND_COLOR="
        f"{(config.windows.window or {}).get('backgroundColor', '').removeprefix('#')}",
        f"-DKASUMI_WINDOW_WIDTH={(config.windows.window or {}).get('width', 1080)}",
        f"-DKASUMI_WINDOW_HEIGHT={(config.windows.window or {}).get('height', 720)}",
        f"-DKASUMI_WINDOW_MIN_WIDTH={(config.windows.window or {}).get('minWidth', 320)}",
        f"-DKASUMI_WINDOW_MIN_HEIGHT={(config.windows.window or {}).get('minHeight', 240)}",
        f"-DKASUMI_WINDOW_MAX_WIDTH={(config.windows.window or {}).get('maxWidth', 0)}",
        f"-DKASUMI_WINDOW_MAX_HEIGHT={(config.windows.window or {}).get('maxHeight', 0)}",
        f"-DKASUMI_WINDOW_RESIZABLE="
        f"{'OFF' if not (config.windows.window or {}).get('resizable', True) else 'ON'}",
        "-DKASUMI_ERROR_PAGE_BACKGROUND_COLOR="
        f"{(config.windows.error_page or {}).get('backgroundColor', '').removeprefix('#')}",
        "-DKASUMI_ERROR_PAGE_CARD_COLOR="
        f"{(config.windows.error_page or {}).get('cardColor', '').removeprefix('#')}",
        "-DKASUMI_ERROR_PAGE_BORDER_COLOR="
        f"{(config.windows.error_page or {}).get('borderColor', '').removeprefix('#')}",
        "-DKASUMI_ERROR_PAGE_TEXT_COLOR="
        f"{(config.windows.error_page or {}).get('textColor', '').removeprefix('#')}",
        "-DKASUMI_ERROR_PAGE_MUTED_TEXT_COLOR="
        f"{(config.windows.error_page or {}).get('mutedTextColor', '').removeprefix('#')}",
        "-DKASUMI_ERROR_PAGE_ACCENT_COLOR="
        f"{(config.windows.error_page or {}).get('accentColor', '').removeprefix('#')}",
        "-DKASUMI_ERROR_PAGE_ERROR_COLOR="
        f"{(config.windows.error_page or {}).get('errorColor', '').removeprefix('#')}",
        "-DKASUMI_ERROR_PAGE_TITLE="
        f"{(config.windows.error_page or {}).get('title', '')}",
        "-DKASUMI_ERROR_PAGE_HINT="
        f"{(config.windows.error_page or {}).get('hint', '')}",
        "-DKASUMI_CRASH_ENABLED="
        f"{'ON' if (config.windows.crash or {}).get('enabled', True) else 'OFF'}",
        "-DKASUMI_CRASH_DIALOG="
        f"{'ON' if (config.windows.crash or {}).get('dialog', True) else 'OFF'}",
        "-DKASUMI_CRASH_STACK_TRACE="
        f"{'ON' if (config.windows.crash or {}).get('stackTrace', True) else 'OFF'}",
        "-DKASUMI_CRPC_ENABLED="
        f"{'ON' if (config.windows.crpc or {}).get('enabled', False) else 'OFF'}",
        "-DKASUMI_CRPC_BASE_URL="
        f"{(config.windows.crpc or {}).get('baseUrl', '')}",
        "-DKASUMI_CRPC_KEY="
        f"{(config.windows.crpc or {}).get('key', '')}",
        f"-DKASUMI_APP_ICON={window_icon.as_posix() if window_icon else ''}",
        f"-DKASUMI_TRAY_ICON={tray_icon.as_posix() if tray_icon else ''}",
        *cmake_toolchain_arguments(
            bundle_webview2_loader,
            False,
            build_directory,
        ),
    ]
    environment = windows_build_environment()
    run(configure, env=environment)
    run(
        [
            cmake_tool("cmake"),
            "--build",
            str(build_directory),
            "--config",
            "Release",
        ],
        env=environment,
    )
    if stage_output:
        stage_windows_example_build(
            config,
            external_web,
            bundle_webview2_loader,
        )


def build_android_sdk() -> None:
    if ANDROID_LOCAL_REPO.exists():
        shutil.rmtree(ANDROID_LOCAL_REPO)
    command, cwd = android_gradle(ROOT / "android")
    run(
        [
            *command,
            ":kasumi:assembleRelease",
            ":kasumi:publishReleasePublicationToLocalRepository",
        ],
        cwd=cwd,
        env=android_gradle_environment(),
    )


def android_app_gradle_arguments(config: KasumiConfig) -> list[str]:
    webview = config.android.webview
    if webview is None:
        raise RuntimeError("android.webview is required for Android builds.")
    launcher_icon = prepare_android_icon(config)
    return [
        f"-PksmPackageName={config.android.package_name}",
        f"-PksmVersion={config.android.version}",
        f"-PksmCommands={','.join(config.android.commands)}",
        f"-PksmFrameworkPlugins="
        f"{','.join(config.android.framework_plugins)}",
        f"-PksmAppPlugins={','.join(config.android.app_plugins)}",
        f"-PksmPermissions={','.join(config.android.permissions)}",
        f"-PksmShellAllowedOrigins="
        f"{','.join(config.android.shell_allowed_origins)}",
        f"-PksmHttpAllowedOrigins="
        f"{','.join(config.android.http_allowed_origins)}",
        f"-PksmWebViewProductionEntry={webview.production_entry}",
        f"-PksmWebViewDevelopmentEntries="
        f"{','.join(webview.development_entries)}",
        f"-PksmWebViewSupportedHtmlFiles="
        f"{','.join(webview.supported_html_files)}",
        f"-PksmLauncherIcon={launcher_icon}",
    ]


def prepare_android_icon(config: KasumiConfig) -> str:
    project = ROOT / "examples" / "android-host"
    icon = resolve_project_icon(
        ROOT,
        (config.android.icons or {}).get("android"),
        ".png",
        "configuration.icons.android",
    )
    resource_directory = project / ".ksm" / "android-res"
    shutil.rmtree(resource_directory, ignore_errors=True)
    if icon is None:
        return "@android:drawable/sym_def_app_icon"
    drawable_directory = resource_directory / "drawable"
    drawable_directory.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(icon, drawable_directory / "ksm_launcher.png")
    return "@drawable/ksm_launcher"


def development_url(config: KasumiConfig) -> str:
    webview = config.android.webview
    if webview is None:
        raise RuntimeError("android.webview is required for development.")
    entries = webview.development_entries
    return next(
        (entry for entry in entries if entry.endswith(".html")),
        entries[0],
    )


def build_android_example(
    config: KasumiConfig,
    stage_output: bool = False,
) -> None:
    build_android_sdk()
    project = ROOT / "examples" / "android-host"
    command, cwd = android_gradle(project)
    run(
        [
            *command,
            *android_app_gradle_arguments(config),
            "assembleDebug",
        ],
        cwd=cwd,
        env=android_gradle_environment(),
    )
    if stage_output:
        source = (
            project
            / "app"
            / "build"
            / "outputs"
            / "apk"
            / "debug"
            / "app-debug.apk"
        )
        stage_asset(
            source,
            app_release_directory(config.android.version),
            f"kasumi-android-example-{config.android.version}.apk",
        )


def build(
    platforms: tuple[str, ...],
    targets: tuple[str, ...],
    config: KasumiConfig,
    external_web: bool = False,
    bundle_webview2_loader: bool = False,
    multi_view: bool = False,
) -> None:
    frontend_checks()
    release_version(config)
    if "windows" in platforms:
        if "sdk" in targets:
            build_windows_sdk(bundle_webview2_loader)
        if "example" in targets:
            build_windows_example(
                config,
                external_web,
                bundle_webview2_loader,
                multi_view,
                True,
            )
    if "android" in platforms:
        if "sdk" in targets:
            build_android_sdk()
        if "example" in targets:
            build_android_example(config, True)


def test_windows_example(
    config: KasumiConfig,
    bundle_webview2_loader: bool = False,
    enable_smoke_test: bool = False,
) -> None:
    build_windows_example(
        config,
        False,
        bundle_webview2_loader,
        enable_smoke_test=enable_smoke_test,
    )
    run(
        [
            cmake_tool("ctest"),
            "--test-dir",
            str(windows_example_build_directory(bundle_webview2_loader)),
            "-C",
            "Release",
            "--output-on-failure",
        ]
    )


def test_windows(
    config: KasumiConfig,
    bundle_webview2_loader: bool = False,
) -> None:
    build_windows_sdk(bundle_webview2_loader, True)
    run(
        [
            cmake_tool("ctest"),
            "--test-dir",
            str(windows_sdk_build_directory(bundle_webview2_loader)),
            "-C",
            "Release",
            "--output-on-failure",
        ]
    )
    test_windows_example(config, bundle_webview2_loader, True)


def test_android(config: KasumiConfig) -> None:
    build_android_sdk()
    command, cwd = android_gradle(ROOT / "android")
    run(
        [
            *command,
            ":kasumi:testDebugUnitTest",
            ":app:testDebugUnitTest",
            ":app:assembleDebugAndroidTest",
        ],
        cwd=cwd,
        env=android_gradle_environment(),
    )
    build_android_example(config)


def test(
    platforms: tuple[str, ...],
    targets: tuple[str, ...],
    config: KasumiConfig,
    bundle_webview2_loader: bool = False,
) -> None:
    frontend_checks(include_contract=True)
    run(
        [
            sys.executable,
            "-m",
            "unittest",
            "tests.test_kasumi_config",
            "tests.test_update_docs",
        ]
    )
    if "windows" in platforms:
        if "sdk" in targets:
            test_windows(config, bundle_webview2_loader)
        elif "example" in targets:
            test_windows_example(config, bundle_webview2_loader)
    if "android" in platforms:
        if "sdk" in targets:
            test_android(config)
        elif "example" in targets:
            build_android_example(config)


def release_version(config: KasumiConfig) -> str:
    version = read_version(ROOT)
    configured = {
        config.windows.version,
        config.android.version,
    }
    if configured != {version}:
        raise ValueError(
            "Application versions must match version.json. "
            "Run pnpm version:sync."
        )
    return version


def release_directory(version: str) -> Path:
    if not version or Path(version).name != version:
        raise ValueError(f"Invalid release version: {version}")
    return RELEASE_ROOT / "kasumi" / version


def app_release_directory(version: str) -> Path:
    if not version or Path(version).name != version:
        raise ValueError(f"Invalid release version: {version}")
    return RELEASE_ROOT / "app" / version


def stage_asset(
    source: Path,
    directory: Path,
    name: str | None = None,
) -> Path:
    destination = directory / (name or source.name)
    destination.parent.mkdir(parents=True, exist_ok=True)
    if destination.exists():
        destination.unlink()
    shutil.copy2(source, destination)
    return destination


def stage_release_asset(source: Path, version: str) -> Path:
    return stage_asset(source, release_directory(version))


def stage_app_asset(source: Path, version: str) -> Path:
    return stage_asset(source, app_release_directory(version))


def stage_windows_example_build(
    config: KasumiConfig,
    external_web: bool,
    bundle_webview2_loader: bool,
) -> None:
    output = windows_example_output_directory(bundle_webview2_loader)
    directory = app_release_directory(config.windows.version)
    executable = output / "kasumi_win32_example.exe"
    if not executable.is_file():
        raise FileNotFoundError(f"Windows example executable not found: {executable}")
    stage_asset(executable, directory)
    if bundle_webview2_loader:
        loader = output / "WebView2Loader.dll"
        if not loader.is_file():
            raise FileNotFoundError(f"WebView2 loader not found: {loader}")
        stage_asset(loader, directory)
    if external_web:
        web = output / "web"
        if not web.is_dir():
            raise FileNotFoundError(f"External web assets not found: {web}")
        destination = directory / "web"
        if destination.exists():
            shutil.rmtree(destination)
        shutil.copytree(web, destination)


def write_release_manifest(version: str) -> None:
    directory = release_directory(version)
    windows_sdk = directory / f"kasumi-windows-sdk-{version}.zip"
    android_maven = directory / f"kasumi-android-maven-{version}.zip"
    if not windows_sdk.is_file() or not android_maven.is_file():
        return
    run(
        [
            sys.executable,
            str(ROOT / "tools" / "release_manifest.py"),
            "--version",
            version,
            "--windows-sdk",
            str(windows_sdk),
            "--android-maven",
            str(android_maven),
            "--output",
            str(directory / "kasumi-release.json"),
        ]
    )


def package_windows_sdk(
    version: str,
    bundle_webview2_loader: bool = False,
) -> None:
    build_windows_sdk(bundle_webview2_loader)
    build_directory = windows_sdk_build_directory(bundle_webview2_loader)
    run(
        [
            cmake_tool("cpack"),
            "--config",
            str(build_directory / "CPackConfig.cmake"),
            "-C",
            "Release",
            "-B",
            str(build_directory / "packages"),
        ]
    )
    archive = (
        build_directory
        / "packages"
        / f"kasumi-windows-sdk-{version}.zip"
    )
    if not archive.is_file():
        raise FileNotFoundError(f"Windows SDK archive not found: {archive}")
    stage_release_asset(archive, version)


def windows_example_output_directory(
    bundle_webview2_loader: bool = False,
) -> Path:
    build_directory = windows_example_build_directory(bundle_webview2_loader)
    release = build_directory / "Release"
    return release if release.is_dir() else build_directory


def package_windows_example(
    config: KasumiConfig,
    version: str,
    external_web: bool = False,
    bundle_webview2_loader: bool = False,
    multi_view: bool = False,
) -> None:
    build_windows_example(
        config,
        external_web,
        bundle_webview2_loader,
        multi_view,
    )
    output = windows_example_output_directory(bundle_webview2_loader)
    package_dir = (
        windows_example_build_directory(bundle_webview2_loader) / "packages"
    )
    package_dir.mkdir(parents=True, exist_ok=True)
    package_name = (
        f"{config.windows.package_name}-{config.windows.version}"
    )
    staging = package_dir / package_name
    if staging.exists():
        shutil.rmtree(staging)
    staging.mkdir()

    executable = output / "kasumi_win32_example.exe"
    if not executable.is_file():
        raise FileNotFoundError(f"Windows example executable not found: {executable}")
    shutil.copy2(executable, staging / executable.name)

    if bundle_webview2_loader:
        loader = output / "WebView2Loader.dll"
        if not loader.is_file():
            raise FileNotFoundError(f"WebView2 loader not found: {loader}")
        shutil.copy2(loader, staging / loader.name)

    if external_web:
        web = output / "web"
        if not web.is_dir():
            raise FileNotFoundError(f"External web assets not found: {web}")
        shutil.copytree(web, staging / "web")

    archive = package_dir / f"{package_name}.zip"
    if archive.exists():
        archive.unlink()
    shutil.make_archive(
        str(package_dir / package_name),
        "zip",
        root_dir=staging,
    )
    stage_app_asset(archive, version)


def package_android_sdk(version: str) -> None:
    build_android_sdk()
    build_version = android_sdk_version()
    if build_version != version:
        raise ValueError(
            f"Android SDK version {build_version} does not match {version}."
        )
    ANDROID_SDK_PACKAGE_DIR.mkdir(parents=True, exist_ok=True)
    source = (
        ROOT
        / "android"
        / "kasumi"
        / "build"
        / "outputs"
        / "aar"
        / "kasumi-release.aar"
    )
    shutil.copy2(
        source,
        ANDROID_SDK_PACKAGE_DIR / f"kasumi-android-sdk-{version}.aar",
    )
    maven_repository = ROOT / "android" / "kasumi" / "build" / "repo"
    archive = ANDROID_SDK_PACKAGE_DIR / f"kasumi-android-maven-{version}"
    archive_zip = archive.parent / f"{archive.name}.zip"
    if archive_zip.exists():
        archive_zip.unlink()
    shutil.make_archive(
        str(archive),
        "zip",
        root_dir=maven_repository,
    )
    stage_release_asset(
        ANDROID_SDK_PACKAGE_DIR / f"kasumi-android-sdk-{version}.aar",
        version,
    )
    stage_release_asset(archive_zip, version)


def package_android_example(config: KasumiConfig, version: str) -> None:
    build_android_example(config)
    ANDROID_EXAMPLE_PACKAGE_DIR.mkdir(parents=True, exist_ok=True)
    source = (
        ROOT
        / "examples"
        / "android-host"
        / "app"
        / "build"
        / "outputs"
        / "apk"
        / "debug"
        / "app-debug.apk"
    )
    archive = (
        ANDROID_EXAMPLE_PACKAGE_DIR
        / f"kasumi-android-example-{version}.apk"
    )
    shutil.copy2(
        source,
        archive,
    )
    stage_app_asset(archive, version)


def package(
    platforms: tuple[str, ...],
    targets: tuple[str, ...],
    config: KasumiConfig,
    external_web: bool = False,
    bundle_webview2_loader: bool = False,
    multi_view: bool = False,
) -> None:
    frontend_checks()
    version = release_version(config)
    if "windows" in platforms:
        if "sdk" in targets:
            package_windows_sdk(version, bundle_webview2_loader)
        if "example" in targets:
            package_windows_example(
                config,
                version,
                external_web,
                bundle_webview2_loader,
                multi_view,
            )
    if "android" in platforms:
        if "sdk" in targets:
            package_android_sdk(version)
        if "example" in targets:
            package_android_example(config, version)
    write_release_manifest(version)


def android_adb() -> str:
    candidates = [os.environ.get("ADB"), shutil.which("adb")]
    sdk_roots = [
        os.environ.get("ANDROID_HOME"),
        os.environ.get("ANDROID_SDK_ROOT"),
    ]
    local_properties = ROOT / "android" / "local.properties"
    if local_properties.is_file():
        for line in local_properties.read_text(encoding="utf-8").splitlines():
            if line.startswith("sdk.dir="):
                sdk_roots.append(line.partition("=")[2])
                break
    executable_name = "adb.exe" if os.name == "nt" else "adb"
    for sdk_root in sdk_roots:
        if sdk_root:
            candidates.append(str(Path(sdk_root) / "platform-tools" / executable_name))
    for candidate in candidates:
        if candidate and Path(candidate).is_file():
            return candidate
    raise RuntimeError("adb is required for Android development.")


def android_adb_environment() -> dict[str, str]:
    environment = os.environ.copy()
    if os.name != "nt":
        return environment
    home = os.path.expanduser("~")
    drive, tail = os.path.splitdrive(home)
    environment["HOME"] = home
    environment["USERPROFILE"] = home
    environment["HOMEDRIVE"] = drive
    environment["HOMEPATH"] = tail
    return environment


def start_dev_server(url: str) -> subprocess.Popen[bytes]:
    if not (SHOWCASE_DIR / "index.html").is_file():
        raise FileNotFoundError(
            f"Showcase entry not found: {SHOWCASE_DIR / 'index.html'}"
        )
    server = subprocess.Popen(
        [
            sys.executable,
            "-m",
            "http.server",
            str(DEV_PORT),
            "--bind",
            "127.0.0.1",
            "--directory",
            str(SHOWCASE_DIR),
        ],
        cwd=ROOT,
    )
    deadline = time.monotonic() + 15
    while time.monotonic() < deadline:
        if server.poll() is not None:
            raise RuntimeError("The development server exited before it became ready.")
        try:
            with urllib.request.urlopen(url, timeout=0.5):
                return server
        except (OSError, urllib.error.URLError):
            time.sleep(0.2)
    server.terminate()
    raise RuntimeError(f"The development server did not become ready: {url}")


def stop_dev_server(server: subprocess.Popen[bytes]) -> None:
    if server.poll() is not None:
        return
    server.terminate()
    try:
        server.wait(timeout=5)
    except subprocess.TimeoutExpired:
        server.kill()
        server.wait()


def start_development_app(
    executable: Path,
    url: str,
    multi_view: bool,
) -> subprocess.Popen[bytes]:
    arguments = [str(executable), "--url", url, "--dev"]
    if multi_view:
        arguments.append("--multi-view")
    print(f"Windows development app is running against {url}")
    return subprocess.Popen(arguments, cwd=executable.parent)


def stop_development_app(process: subprocess.Popen[bytes] | None) -> None:
    if process is None or process.poll() is not None:
        return
    if os.name == "nt":
        subprocess.run(
            [
                "taskkill",
                "/pid",
                str(process.pid),
                "/T",
                "/F",
            ],
            check=False,
            capture_output=True,
        )
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
        return
    process.terminate()
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()


def install_android_apk(
    adb: str,
    apk: Path,
    package_name: str,
    environment: dict[str, str],
) -> None:
    result = subprocess.run(
        [adb, "install", "-r", str(apk)],
        capture_output=True,
        env=environment,
        text=True,
    )
    output = f"{result.stdout}{result.stderr}"
    if output:
        print(output, end="")
    if result.returncode == 0:
        return
    if "INSTALL_FAILED_UPDATE_INCOMPATIBLE" not in output:
        raise subprocess.CalledProcessError(
            result.returncode,
            result.args,
            output=output,
        )
    subprocess.run(
        [adb, "uninstall", package_name],
        check=False,
        env=environment,
    )
    run([adb, "install", str(apk)], env=environment)


def dev_windows(
    config_path: Path,
    config: KasumiConfig,
    bundle_webview2_loader: bool = False,
    multi_view: bool = False,
) -> None:
    build_windows_example(config, False, bundle_webview2_loader, multi_view)
    url = development_url(config)
    server = start_dev_server(url)
    executable = (
        windows_example_output_directory(bundle_webview2_loader)
        / "kasumi_win32_example.exe"
    )
    if not executable.is_file():
        stop_dev_server(server)
        raise FileNotFoundError(
            f"Windows example executable not found: {executable}"
        )
    extension_paths = tuple(
        (ROOT / extension["manifest"]).resolve()
        for extension in config.extensions
    )
    snapshot = collect_snapshot(ROOT, config_path, extension_paths)
    try:
        config_label = config_path.relative_to(ROOT).as_posix()
    except ValueError:
        config_label = str(config_path)
    app_process: subprocess.Popen[bytes] | None = None
    try:
        app_process = start_development_app(executable, url, multi_view)
        print(
            f"Watching {config_label}, windows/, examples/win32-host/, "
            "and extensions/ for backend changes."
        )
        pending_changes: list[str] = []
        pending_since: float | None = None
        while app_process.poll() is None:
            time.sleep(DEV_WATCH_INTERVAL_SECONDS)
            current = collect_snapshot(ROOT, config_path, extension_paths)
            changes = changed_files(snapshot, current, ROOT)
            snapshot = current
            if changes:
                pending_changes = changes
                pending_since = time.monotonic()
                continue
            if (
                pending_since is None
                or time.monotonic() - pending_since
                < DEV_WATCH_DEBOUNCE_SECONDS
            ):
                continue
            changes = pending_changes
            pending_changes = []
            pending_since = None
            print(f"Backend change detected: {', '.join(changes)}")
            try:
                next_config = read_app_config(config_path)
            except (ConfigError, OSError, ValueError) as error:
                print(
                    f"Configuration reload failed; keeping the current app. "
                    f"{error}",
                    file=sys.stderr,
                )
                continue

            previous_executable = executable
            stop_development_app(app_process)
            app_process = None
            try:
                print("Rebuilding the Windows development host...")
                build_windows_example(
                    next_config,
                    False,
                    bundle_webview2_loader,
                    multi_view,
                )
                executable = (
                    windows_example_output_directory(
                        bundle_webview2_loader
                    )
                    / "kasumi_win32_example.exe"
                )
                if not executable.is_file():
                    raise FileNotFoundError(
                        f"Windows example executable not found: {executable}"
                    )
                config = next_config
                url = development_url(config)
                app_process = start_development_app(
                    executable,
                    url,
                    multi_view,
                )
                print("Windows development host reloaded.")
            except Exception as error:
                print(
                    f"Windows rebuild failed; restoring the previous app. "
                    f"{error}",
                    file=sys.stderr,
                )
                try:
                    app_process = start_development_app(
                        previous_executable,
                        url,
                        multi_view,
                    )
                except OSError as restart_error:
                    print(
                        f"Could not restore the previous app. "
                        f"{restart_error}",
                        file=sys.stderr,
                    )
                    return
    finally:
        stop_development_app(app_process)
        stop_dev_server(server)


def dev_android(config: KasumiConfig) -> None:
    build_android_example(config)
    adb = android_adb()
    environment = android_adb_environment()
    url = development_url(config)
    apk = (
        ROOT
        / "examples"
        / "android-host"
        / "app"
        / "build"
        / "outputs"
        / "apk"
        / "debug"
        / "app-debug.apk"
    )
    if not apk.is_file():
        raise FileNotFoundError(f"Android example APK not found: {apk}")
    run(
        [adb, "reverse", f"tcp:{DEV_PORT}", f"tcp:{DEV_PORT}"],
        env=environment,
    )
    server: subprocess.Popen[bytes] | None = None
    try:
        server = start_dev_server(url)
        install_android_apk(
            adb,
            apk,
            config.android.package_name,
            environment,
        )
        run(
            [
                adb,
                "shell",
                "am",
                "force-stop",
                config.android.package_name,
            ],
            env=environment,
        )
        run(
            [
                adb,
                "shell",
                "am",
                "start",
                "-n",
                f"{config.android.package_name}/.MainActivity",
                "--es",
                "ksmDevUrl",
                url,
            ],
            env=environment,
        )
        print(f"Android development app is running against {url}")
        try:
            while True:
                time.sleep(1)
        except KeyboardInterrupt:
            pass
    finally:
        if server:
            stop_dev_server(server)
        subprocess.run(
            [
                adb,
                "shell",
                "am",
                "force-stop",
                config.android.package_name,
            ],
            check=False,
            env=environment,
        )
        subprocess.run(
            [adb, "reverse", "--remove", f"tcp:{DEV_PORT}"],
            check=False,
            env=environment,
        )


def dev(
    platforms: tuple[str, ...],
    config_path: Path,
    config: KasumiConfig,
    bundle_webview2_loader: bool = False,
    multi_view: bool = False,
) -> None:
    if len(platforms) != 1:
        raise RuntimeError("dev requires exactly one platform.")
    frontend_checks()
    if platforms[0] == "windows":
        dev_windows(
            config_path,
            config,
            bundle_webview2_loader,
            multi_view,
        )
        return
    dev_android(config)


def add_platform_option(
    parser: argparse.ArgumentParser,
    default: str = "all",
) -> None:
    parser.add_argument(
        "--platform",
        choices=("all", *PLATFORMS),
        default=None,
        help="select the target platform",
    )
    parser.add_argument(
        "--windows",
        action="store_true",
        help="select the Windows platform",
    )
    parser.add_argument(
        "--android",
        action="store_true",
        help="select the Android platform",
    )
    parser.add_argument(
        "--all",
        dest="all_platforms",
        action="store_true",
        help="select Windows and Android",
    )
    parser.set_defaults(platform_default=default)


def add_target_option(parser: argparse.ArgumentParser) -> None:
    parser.add_argument(
        "--target",
        choices=TARGETS,
        default="all",
        help="select SDK, example, or both",
    )


def add_external_web_option(parser: argparse.ArgumentParser) -> None:
    parser.add_argument(
        "--external-web",
        action="store_true",
        help="build or package the Windows example with external web assets",
    )


def add_webview2_option(parser: argparse.ArgumentParser) -> None:
    parser.add_argument(
        "--with-webview2-loader",
        dest="bundle_webview2_loader",
        action="store_true",
        help=(
            "Windows only: bundle WebView2Loader.dll instead of statically "
            "linking the system WebView2 loader"
        ),
    )


def add_multi_view_option(parser: argparse.ArgumentParser) -> None:
    parser.add_argument(
        "--multi-view",
        action="store_true",
        help="Windows example only: start two WebViews in one window",
    )


def add_config_option(parser: argparse.ArgumentParser) -> None:
    parser.add_argument(
        "--config",
        default=str(CONFIG_FILE),
        help="application configuration file",
    )


def start() -> None:
    cli_args = sys.argv[1:]
    if cli_args and cli_args[0] == "docs":
        docs_args = cli_args[1:] or ["--help"]
        run(
            [
                sys.executable,
                str(ROOT / "tools" / "update_docs.py"),
                *docs_args,
            ]
        )
        return

    parser = argparse.ArgumentParser(prog="ksm")
    subparsers = parser.add_subparsers(dest="command", required=True)
    subparsers.add_parser("codegen")
    subparsers.add_parser("validate")
    version_parser = subparsers.add_parser("version")
    version_parser.add_argument(
        "action",
        choices=("show", "sync", "check"),
        nargs="?",
        default="show",
    )

    build_parser = subparsers.add_parser(
        "build",
        description="Build Windows by default. Use --android or --all for other targets.",
    )
    add_platform_option(build_parser, default="windows")
    add_target_option(build_parser)
    add_external_web_option(build_parser)
    add_webview2_option(build_parser)
    add_multi_view_option(build_parser)
    add_config_option(build_parser)

    test_parser = subparsers.add_parser("test")
    add_platform_option(test_parser)
    add_target_option(test_parser)
    add_webview2_option(test_parser)
    add_config_option(test_parser)

    package_parser = subparsers.add_parser("package")
    add_platform_option(package_parser)
    add_target_option(package_parser)
    add_external_web_option(package_parser)
    add_webview2_option(package_parser)
    add_multi_view_option(package_parser)
    add_config_option(package_parser)

    dev_parser = subparsers.add_parser(
        "dev",
        description="Run the Windows development host by default.",
    )
    add_platform_option(dev_parser, default="windows")
    add_webview2_option(dev_parser)
    add_multi_view_option(dev_parser)
    add_config_option(dev_parser)

    docs_parser = subparsers.add_parser(
        "docs",
        add_help=False,
        description="Read and update Kasumi online documentation.",
    )
    docs_parser.add_argument("docs_args", nargs=argparse.REMAINDER)
    args = parser.parse_args()

    if args.command == "docs":
        run(
            [
                sys.executable,
                str(ROOT / "tools" / "update_docs.py"),
                *args.docs_args,
            ]
        )
    elif args.command == "version":
        manage_version(args.action)
    elif args.command == "validate":
        validate_protocol()
    elif args.command == "codegen":
        codegen()
    elif args.command == "build":
        config = read_app_config(resolve_config_path(args.config))
        build(
            resolve_platform_selection(args),
            resolve_targets(args.target),
            config,
            args.external_web,
            args.bundle_webview2_loader,
            args.multi_view,
        )
    elif args.command == "test":
        config = read_app_config(resolve_config_path(args.config))
        test(
            resolve_platform_selection(args),
            resolve_targets(args.target),
            config,
            args.bundle_webview2_loader,
        )
    elif args.command == "package":
        config = read_app_config(resolve_config_path(args.config))
        package(
            resolve_platform_selection(args),
            resolve_targets(args.target),
            config,
            args.external_web,
            args.bundle_webview2_loader,
            args.multi_view,
        )
    else:
        config_path = resolve_config_path(args.config)
        config = read_app_config(config_path)
        dev(
            resolve_platform_selection(args),
            config_path,
            config,
            args.bundle_webview2_loader,
            args.multi_view,
        )


if __name__ == "__main__":
    start()
