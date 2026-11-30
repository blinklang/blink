# Reads test files; prints "<path>\tpinned" for a file whose every blink build
# names its mode, and "<path>\tdefault_vs_one_unit" for a file that builds in
# the default mode and also with --no-per-module.
function name_of(l) { match(l, /fn [a-z_0-9]+/); return substr(l, RSTART + 3, RLENGTH - 3) }
function why(i, what) { if (dbg) print file ":" i ": " what ": " lines[i] > "/dev/stderr" }
function params_of(l,   t) { t = l; sub(/^[^(]*\(/, "", t); sub(/\).*$/, "", t); return t }
# The first {name} in line i that stands for a build mode or its arguments.
function mode_placeholder(i) {
    if (match(lines[i], /\{[a-z_]*(args|flag|cmd|mode|opt|vars|extra|rest)[a-z_]*\}/)) return substr(lines[i], RSTART + 1, RLENGTH - 2)
    return ""
}
function is_param(f, name,   t, parts, np, k) {
    t = params_of(defline[f])
    np = split(t, parts, /, */)
    for (k = 1; k <= np; k++) { sub(/:.*/, "", parts[k]); if (parts[k] == name) return 1 }
    return 0
}
# 1 when some call of fn p reaches its build with no mode named. A mode held
# in a parameter of the caller is followed up one more call level.
function call_sites_open(p, ph, depth,   j, calls, c, seg, o, id, k, ids, ni) {
    calls = 0; o = 0
    for (j = 1; j <= n; j++) {
        if (isdef[j] || index(lines[j], p "(") == 0) continue
        if (lines[j] ~ /"(check|daemon|explain|fmt|query|doc|audit|llms|version)( [^"]*)?"/ && lines[j] !~ /"(build|run|test)[ "]/) continue
        calls++
        c = lines[j]
        if (c ~ /--per-module|--no-per-module|__emit-per-module|BLINK_PER_MODULE/) continue
        if (depth < 3 && fn_of[j] != "" && match(c, /\{[a-z_]*(args|flag|cmd|mode|opt|vars|extra|rest)[a-z_]*\}/)) {
            id = substr(c, RSTART + 1, RLENGTH - 2)
            if (is_param(fn_of[j], id) && !call_sites_open(fn_of[j], id, depth + 1)) continue
        }
        seg = substr(c, index(c, p "(") + length(p) + 1); sub(/\).*$/, "", seg)
        gsub(/"[^"]*\{[a-z_]*(args|flag|cmd|mode|opt|vars|extra|rest)[a-z_]*\}[^"]*"/, "", seg)
        if (seg !~ /"/ && has_pin_in_fn[fn_of[j]]) continue
        if (depth < 3 && fn_of[j] != "") {
            gsub(/"[^"]*"/, "", seg)
            ni = split(seg, ids, /, */)
            for (k = 1; k <= ni; k++) {
                id = ids[k]; gsub(/ /, "", id)
                if (id ~ /(args|flag|cmd|mode|opt|vars|extra|rest)/ && is_param(fn_of[j], id)) {
                    if (!call_sites_open(fn_of[j], id, depth + 1)) { c = ""; break }
                }
            }
            if (c == "") continue
        }
        o = 1; why(j, "call without a mode")
    }
    if (calls == 0) { o = 1 }
    return o
}
function finish(   i, j, L, s, p, calls, open, starts, pinned_here, unsure, scrub, anypin, positive, negative, c, ph, seg) {
    if (file == "") return
    delete has_pin_in_fn
    open = 0; starts = 0; unsure = 0; scrub = 0; anypin = 0; positive = 0; negative = 0
    for (i = 1; i <= n; i++) {
        L = lines[i]
        if (L ~ /-u BLINK_PER_MODULE/) scrub = 1
        if (L ~ /--per-module|--no-per-module|__emit-per-module|BLINK_PER_MODULE/) anypin = 1
        if (L ~ /--per-module|__emit-per-module|BLINK_PER_MODULE=1|-u BLINK_PER_MODULE/) positive = 1
        if (L ~ /--no-per-module|BLINK_PER_MODULE=0/) negative = 1
        if (!isdef[i] && L ~ /\[[^]]*""[^]]*(--per-module|--no-per-module)|(--per-module|--no-per-module)[^[]*""[^]]*\]/) { open = 1; why(i, "list holds the default") }
        if (L ~ /--per-module|--no-per-module|__emit-per-module|BLINK_PER_MODULE/) has_pin_in_fn[fn_of[i]] = 1
        if (!isdef[i] && L ~ /= *"[^"]*build\/blink" *$/) unsure = 1
    }
    for (i = 1; i <= n; i++) {
        L = lines[i]
        if (isdef[i]) continue
        s = 0
        if (L ~ /__emit-per-module/) s = 1
        else if (L ~ /compile_test_helpers\.(build_bin|build_bin_xmod|run_via_cli|run_xmod|compile_and_run|emit_c_via_cli)\(/) s = 1
        else if (L ~ /build\/blink|\$B |BLINK_BIN=/ && L !~ /cp \{|readlink|ln -s|chmod|-e / && L !~ nonbuild) s = 1
        if (!s) continue
        starts++
        pinned_here = (L ~ /--per-module|--no-per-module|__emit-per-module|BLINK_PER_MODULE/) || (L ~ /\{env_of\(/ && scrub)
        if (pinned_here) continue
        ph = mode_placeholder(i)
        if (ph != "" && fn_of[i] != "" && is_param(fn_of[i], ph)) {
            if (call_sites_open(fn_of[i], ph, 0)) open = 1
            continue
        }
        if (ph != "" && has_pin_in_fn[fn_of[i]]) continue
        open = 1; why(i, "build without a mode")
    }
    if (starts > 0 && !open && anypin && !unsure) print file "\tpinned"
    if (negative && open) print file "\tdefault_vs_one_unit"
}
BEGIN { nonbuild = "(build/blink|\\$B|\\}) +(check|daemon|explain|fmt|query|doc|audit|llms|version|__[a-z_-]+)|\"(check|daemon|explain|fmt|query|doc|audit|llms|version|__[a-z_-]+)\"" }
FNR == 1 { finish(); file = FILENAME; n = 0; cur = "" }
/^[ \t]*\/\// { next }
{
    n++; lines[n] = $0; isdef[n] = ($0 ~ /^(pub )?fn [a-z_0-9]+/)
    if (isdef[n]) { cur = name_of($0); defline[cur] = $0 }
    else if ($0 ~ /^test /) cur = ""
    fn_of[n] = cur
}
END { finish() }
