import os
import platform
import subprocess
import sys

import methods

# NOTE: The multiprocessing module is not compatible with SCons due to conflict on cPickle


compatibility_platform_aliases = {
    "osx": "macos",
    "iphone": "ios",
    "x11": "linuxbsd",
    "javascript": "web",
}

# CPU architecture options.
architectures = ["x86_32", "x86_64", "arm32", "arm64", "rv64", "ppc32", "ppc64", "wasm32", "wasm64", "loongarch64", "sparc64", "mips64", "alpha", "hppa", "arc32", "arc64"]
architecture_aliases = {
    "x86": "x86_32",
    "x64": "x86_64",
    "amd64": "x86_64",
    "armv7": "arm32",
    "armv7a": "arm32",
    "armv8": "arm64",
    "arm64v8": "arm64",
    "aarch64": "arm64",
    "rv": "rv64",
    "riscv": "rv64",
    "riscv64": "rv64",
    "ppcle": "ppc32",
    "ppc": "ppc32",
    "ppc64le": "ppc64",
    "ppc64v1": "ppc64",
    "ppc64v2": "ppc64",
    "loong64": "loongarch64",
    "v9": "sparc64",
    "sparc": "sparc64",
    "sparcv9": "sparc64",
    "sun4v": "sparc64",
    "mips64": "mips64",
    "mips64le": "mips64",
    "mipsel64": "mips64",
    "mips64el": "mips64",
    "mips3": "mips64",
    "mips3le": "mips64",
    "mipsel3": "mips64",
    "alpha64": "alpha",
    "alpha64el": "alpha",
    "decalpha": "alpha",
    "parisc": "hppa",
    "pa-risc": "hppa",
    "hppa64": "hppa",
    "hs38": "arc32",
    "hs": "arc32",
    "hs6x": "arc64",
}


def detect_arch():
    host_machine = platform.machine().lower()
    if host_machine in architectures:
        return host_machine
    elif host_machine in architecture_aliases.keys():
        return architecture_aliases[host_machine]
    elif "86" in host_machine:
        # Catches x86, i386, i486, i586, i686, etc.
        return "x86_32"
    else:
        methods.print_warning(f'Unsupported CPU architecture: "{host_machine}". Falling back to x86_64.')
        return "x86_64"


def validate_arch(arch, platform_name, supported_arches):
    if arch not in supported_arches:
        methods.print_error(
            'Unsupported CPU architecture "%s" for %s. Supported architectures are: %s.'
            % (arch, platform_name, ", ".join(supported_arches))
        )
        sys.exit(255)


def get_build_version(short):
    import version

    name = "custom_build"
    if os.getenv("BUILD_NAME") is not None:
        name = os.getenv("BUILD_NAME")
    v = "%d.%d" % (version.major, version.minor)
    if version.patch > 0:
        v += ".%d" % version.patch
    status = version.status
    if not short:
        if os.getenv("GODOT_VERSION_STATUS") is not None:
            status = str(os.getenv("GODOT_VERSION_STATUS"))
        v += ".%s.%s" % (status, name)
    return v


def lipo(prefix, suffix):
    from pathlib import Path

    target_bin = ""
    lipo_command = ["lipo", "-create"]
    arch_found = 0

    for arch in architectures:
        bin_name = prefix + "." + arch + suffix
        if Path(bin_name).is_file():
            target_bin = bin_name
            lipo_command += [bin_name]
            arch_found += 1

    if arch_found > 1:
        target_bin = prefix + ".fat" + suffix
        lipo_command += ["-output", target_bin]
        subprocess.run(lipo_command)

    return target_bin


def get_mvk_sdk_path(osname):
    def int_or_zero(i):
        try:
            return int(i)
        except (TypeError, ValueError):
            return 0

    def ver_parse(a):
        return [int_or_zero(i) for i in a.split(".")]

    dirname = os.path.expanduser("~/VulkanSDK")
    if not os.path.exists(dirname):
        return ""

    ver_min = ver_parse("1.3.231.0")
    ver_num = ver_parse("0.0.0.0")
    files = os.listdir(dirname)
    lib_name_out = dirname
    for file in files:
        if os.path.isdir(os.path.join(dirname, file)):
            ver_comp = ver_parse(file)
            if ver_comp > ver_num and ver_comp >= ver_min:
                # Try new SDK location.
                lib_name = os.path.join(os.path.join(dirname, file), "macOS/lib/MoltenVK.xcframework/" + osname + "/")
                if os.path.isfile(os.path.join(lib_name, "libMoltenVK.a")):
                    ver_num = ver_comp
                    lib_name_out = os.path.join(os.path.join(dirname, file), "macOS/lib/MoltenVK.xcframework")
                else:
                    # Try old SDK location.
                    lib_name = os.path.join(
                        os.path.join(dirname, file), "MoltenVK/MoltenVK.xcframework/" + osname + "/"
                    )
                    if os.path.isfile(os.path.join(lib_name, "libMoltenVK.a")):
                        ver_num = ver_comp
                        lib_name_out = os.path.join(os.path.join(dirname, file), "MoltenVK/MoltenVK.xcframework")

    return lib_name_out


def detect_endianness(env):
    import subprocess
    import tempfile
    import os

    # Determine the compiler executable
    cc = env.subst("$CC")
    if not cc:
        cc = "gcc"
        
    is_msvc = "cl" in os.path.basename(cc).lower()

    # Extract CCFLAGS and CFLAGS where -target and --sysroot are stored
    # env.subst() evaluates SCons variables into a final string, which we then split
    extra_flags = env.subst("$CCFLAGS").split() + env.subst("$CFLAGS").split()

    # Windows is almost exclusively little-endian, but we can
    # check architecture macros to be sure.
    if is_msvc:
        test_code = """
#if defined(_M_IX86) || defined(_M_X64) || defined(_M_ARM) || defined(_M_ARM64)
LITTLE_ENDIAN_DETECTED
#else
UNKNOWN_ENDIAN
#endif
        """
        cpp_cmd = [cc, "/E", "/nologo"] + extra_flags
    else:
        test_code = """
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
BIG_ENDIAN_DETECTED
#elif __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
LITTLE_ENDIAN_DETECTED
#else
UNKNOWN_ENDIAN
#endif
        """
        cpp_cmd = [cc, "-E"] + extra_flags

    test_file = None
    try:
        with tempfile.NamedTemporaryFile(mode="w", suffix=".c", delete=False) as f:
            f.write(test_code)
            test_file = f.name

        cpp_cmd.append(test_file)
        
        # Run preprocessor
        result = subprocess.run(cpp_cmd, capture_output=True, text=True, check=True)
        output = result.stdout

        if "BIG_ENDIAN_DETECTED" in output:
            return True
        elif "LITTLE_ENDIAN_DETECTED" in output:
            return False
        else:
            print("Warning: Could not detect endianness from preprocessor")
            return False

    except Exception as e:
        print(f"Warning: Endianness detection failed: {e}")
        return False
        
    finally:
        # Ensure the temporary file is cleaned up
        if test_file and os.path.exists(test_file):
            try:
                os.unlink(test_file)
            except OSError:
                pass


def detect_mvk(env, osname):
    mvk_list = [
        get_mvk_sdk_path(osname),
        "/opt/homebrew/Frameworks/MoltenVK.xcframework",
        "/usr/local/homebrew/Frameworks/MoltenVK.xcframework",
        "/opt/local/Frameworks/MoltenVK.xcframework",
    ]
    if env["vulkan_sdk_path"] != "":
        mvk_list.insert(0, os.path.expanduser(env["vulkan_sdk_path"]))
        mvk_list.insert(
            0,
            os.path.join(os.path.expanduser(env["vulkan_sdk_path"]), "macOS/lib/MoltenVK.xcframework"),
        )
        mvk_list.insert(
            0,
            os.path.join(os.path.expanduser(env["vulkan_sdk_path"]), "MoltenVK/MoltenVK.xcframework"),
        )

    for mvk_path in mvk_list:
        if mvk_path and os.path.isfile(os.path.join(mvk_path, f"{osname}/libMoltenVK.a")):
            print(f"MoltenVK found at: {mvk_path}")
            return mvk_path

    return ""


def detect_and_set_32_bit_arch(env):
    arch = env.get("arch", "")
    special_32_bit_archs = {
        # This is required because programs compiled for HPPA
        # are usually 32-bit (because the 64-bit userland was
        # never finalised).
        "hppa",
        "ppc" # If used by the abbreviation instead of "ppc32"
    }
    
    if arch.endswith("32") or arch in special_32_bit_archs:
        env.Append(CPPDEFINES=["IS_32_BIT"])
