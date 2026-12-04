#!/bin/sh
set -u

PROG=${0##*/}

EX_USAGE=1;  EX_NOINPUT=2; EX_TYPE=3;   EX_NONAME=4
EX_TMP=5;    EX_BUILD=6;   EX_NOFILE=7; EX_INSTALL=8

WORK_DIR=''
STAGE_FILE=''

msg() {
    printf '%s: %s\n' "$PROG" "$*" >&2
}

die() {
    d_code=$1
    shift
    msg "$*"
    exit "$d_code"
}

cleanup() {
    rc=$?
    trap - EXIT HUP INT QUIT PIPE TERM
    [ -n "$STAGE_FILE" ] && rm -f -- "$STAGE_FILE"
    [ -n "$WORK_DIR" ]   && rm -rf -- "$WORK_DIR"
    exit "$rc"
}

trap cleanup EXIT
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 131' QUIT
trap 'exit 141' PIPE
trap 'exit 143' TERM

[ "$#" -eq 1 ] || die "$EX_USAGE" "использование: $PROG путь/к/исходному-файлу"
SRC=$1

if [ ! -f "$SRC" ] || [ ! -r "$SRC" ]; then
    die "$EX_NOINPUT" "исходный файл не найден или не читается: $SRC"
fi

SRC_NAME=${SRC##*/}
SRC_DIR=$(CDPATH='' cd -- "$(dirname -- "$SRC")" && pwd) \
    || die "$EX_NOINPUT" "не удалось определить каталог исходного файла"
SRC_PATH=$SRC_DIR/$SRC_NAME

case $SRC_NAME in
    *.c)                  KIND=c   ;;
    *.cc|*.cpp|*.cxx|*.C) KIND=cxx ;;
    *.tex)                KIND=tex ;;
    *) die "$EX_TYPE" "неподдерживаемый тип исходного файла: $SRC_NAME" ;;
esac

OUT_NAME=$(sed -n \
    's/.*Output:[[:space:]]*\([A-Za-z0-9._+-][A-Za-z0-9._+-]*\).*/\1/p' \
    "$SRC_PATH" | head -n 1)

[ -n "$OUT_NAME" ] \
    || die "$EX_NONAME" "в исходнике нет комментария вида 'Output: имя-файла'"

case $OUT_NAME in
    .|..|-*) die "$EX_NONAME" "недопустимое имя результата: $OUT_NAME" ;;
esac

[ "$OUT_NAME" != "$SRC_NAME" ] \
    || die "$EX_NONAME" "имя результата совпадает с именем исходного файла"

WORK_DIR=$(mktemp -d "${TMPDIR:-/tmp}/posixbuild.XXXXXXXX") \
    || die "$EX_TMP" "mktemp: не удалось создать временный каталог"

TMPDIR=$WORK_DIR
export TMPDIR

cd -- "$WORK_DIR" || die "$EX_TMP" "не удалось перейти во временный каталог"

need_tool() {
    command -v "$1" >/dev/null 2>&1 \
        || die "$EX_BUILD" "не найдена необходимая утилита: $1"
}

case $KIND in
    c)
        CC_BIN=${CC:-cc}
        need_tool "$CC_BIN"
        "$CC_BIN" -std=c11 -Wall -Wextra -pedantic -O2 \
            -o "$OUT_NAME" "$SRC_PATH" \
            || die "$EX_BUILD" "компиляция C завершилась с ошибкой"
        ARTIFACT=$WORK_DIR/$OUT_NAME
        ;;
    cxx)
        CXX_BIN=${CXX:-c++}
        need_tool "$CXX_BIN"
        "$CXX_BIN" -std=c++17 -Wall -Wextra -pedantic -O2 \
            -o "$OUT_NAME" "$SRC_PATH" \
            || die "$EX_BUILD" "компиляция C++ завершилась с ошибкой"
        ARTIFACT=$WORK_DIR/$OUT_NAME
        ;;
    tex)
        need_tool pdflatex
        JOB_NAME=${OUT_NAME%.pdf}
        [ -n "$JOB_NAME" ] \
            || die "$EX_NONAME" "некорректное имя PDF-файла: $OUT_NAME"

        TEXINPUTS=$SRC_DIR:
        export TEXINPUTS

        for pass in 1 2; do
            if ! pdflatex -interaction=nonstopmode -halt-on-error \
                 -output-directory "$WORK_DIR" -jobname "$JOB_NAME" \
                 "$SRC_PATH" >/dev/null 2>&1
            then
                msg "pdflatex: сбой на проходе $pass, конец журнала:"
                [ -f "$WORK_DIR/$JOB_NAME.log" ] \
                    && tail -n 15 "$WORK_DIR/$JOB_NAME.log" >&2
                die "$EX_BUILD" "сборка TeX завершилась с ошибкой"
            fi
        done
        ARTIFACT=$WORK_DIR/$JOB_NAME.pdf
        ;;
esac

[ -f "$ARTIFACT" ] \
    || die "$EX_NOFILE" "сборка сообщила об успехе, но результат не найден"

DEST=$SRC_DIR/$OUT_NAME

if [ -e "$DEST" ] && [ ! -f "$DEST" ]; then
    die "$EX_INSTALL" "путь результата занят не обычным файлом: $DEST"
fi

STAGE_FILE=$SRC_DIR/.$OUT_NAME.new.$$
cp -- "$ARTIFACT" "$STAGE_FILE" \
    || die "$EX_INSTALL" "не удалось скопировать результат в $SRC_DIR"
mv -f -- "$STAGE_FILE" "$DEST" \
    || die "$EX_INSTALL" "не удалось установить файл результата: $DEST"
STAGE_FILE=''

exit 0