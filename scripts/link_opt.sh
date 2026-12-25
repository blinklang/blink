# Sourced by each script and Taskfile command that links a compiler binary. The C the
# compiler emits does not depend on these flags. The opt levels set how fast the linked
# compiler runs. scripts/test_link_opt.sh checks that each link line uses them.
# Installed and bootstrap binaries: -O2, since users run them.
BLINK_LINK_OPT="${BLINK_LINK_OPT--O2}"
# gen1 is rebuilt on every gate run, and its blink emits the C for every corpus
# file. At -O0 the runtime's static inline list accessors stay calls, and the
# emit is about a quarter of corpus work; -O1 nearly halves the emit for a few
# seconds more link. -O2 adds about 8s more link for little more emit speed.
BLINK_GEN1_LINK_OPT="${BLINK_GEN1_LINK_OPT--O1}"
# compiler_identity (src/std_cache_key.bl) takes this build-id in place of a hash of the whole
# binary. The style is named here, as a cc may ask for none or a linker default to a shorter
# one. The macOS linker has no such flag, so a cross link to Linux names BLINK_ELF_BUILD_ID_OPT,
# and a link for the host names BLINK_BUILD_ID_OPT. compiler_identity takes the UUID of a macOS
# binary that zig linked, and hashes one that another linker made.
BLINK_ELF_BUILD_ID_OPT="-Wl,--build-id=sha1"
BLINK_BUILD_ID_OPT=""
if [ "$(uname -s)" = Linux ]; then BLINK_BUILD_ID_OPT="$BLINK_ELF_BUILD_ID_OPT"; fi
