#!/bin/bash
# ArchDroid: prints "export ..." lines with the user's language, for eval by session.sh and
# /etc/profile.d/archdroid.sh. startplasma normally does this; the app's session does not use it.
#   --generate: also build a chosen locale that is missing (locale.gen + locale-gen).
# Later sources win: tablet language (ARCHDROID_LOCALE, from the app), /etc/locale.conf,
# ~/.config/locale.conf, ~/.config/plasma-localerc (System Settings > Region & Language).
# Unusable values (typos, unknown locales) are skipped with a warning: with an invalid LANG
# programs silently fall back to English.
generate=0
[[ ${1:-} == --generate ]] && generate=1
unset LC_ALL
sources=/usr/share/i18n/locales
available=$(locale -a 2>/dev/null)
declare -A value

usable() {
    local name=$1 base=${1%%.*}
    [[ $name =~ ^[A-Za-z0-9_]+(\.[A-Za-z0-9-]+)?(@[a-z]+)?$ ]] || return 1
    [[ $name == C || $name == POSIX || $name == C.UTF-8 ]] && return 0
    grep -qxF -- "$(sed -E 's/\.[Uu][Tt][Ff]-?8/.utf8/' <<<"$name")" <<<"$available" && return 0
    ((generate)) && [[ $name == *.UTF-8 && -f $sources/$base ]] || return 1
    echo "ArchDroid: generating locale $name" >&2
    grep -qE "^$base\.UTF-8[[:space:]]" /etc/locale.gen 2>/dev/null || echo "$name UTF-8" >>/etc/locale.gen
    locale-gen >&2
    available=$(locale -a 2>/dev/null)
    grep -qxF -- "$base.utf8" <<<"$available"
}

take() { # KEY VALUE SOURCE
    local key=$1 val=$2
    val=${val%%#*}; val=${val//[\"\' $'\t\r']/}
    [[ -n $val ]] || return
    case $key in
        LANGUAGE) [[ $val =~ ^[A-Za-z0-9_@:.-]+$ ]] && value[LANGUAGE]=$val ;;
        LANG | LC_CTYPE | LC_NUMERIC | LC_TIME | LC_COLLATE | LC_MONETARY | LC_MESSAGES | LC_PAPER | LC_NAME | \
            LC_ADDRESS | LC_TELEPHONE | LC_MEASUREMENT | LC_IDENTIFICATION)
            # The stock locale.conf says C: not a choice, keep the tablet language.
            [[ $key == LANG && $val == C* && $3 == *locale.conf ]] && return
            if usable "$val"; then value[$key]=$val; else echo "ArchDroid: $key=$val ($3) is not usable, ignored" >&2; fi ;;
    esac
}

value[LANG]=C.UTF-8
[[ -n ${ARCHDROID_LOCALE:-} ]] && take LANG "$ARCHDROID_LOCALE" "tablet language"
for file in /etc/locale.conf "$HOME/.config/locale.conf" "$HOME/.config/plasma-localerc"; do
    [[ -r $file ]] || continue
    while IFS='=' read -r key val || [[ -n $key ]]; do take "$key" "$val" "$file"; done <"$file"
done
for key in "${!value[@]}"; do printf 'export %s=%q\n' "$key" "${value[$key]}"; done
