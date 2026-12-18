#!/bin/sh
set -eu

rm -rf testdir
mkdir -p testdir/sub1 testdir/sub2

printf 'hello world\n' > testdir/a.txt
printf 'hello world\n' > testdir/sub1/b.txt
printf 'hello world\n' > testdir/sub2/c.txt
printf 'unique data\n' > testdir/unique.txt
: > testdir/empty1
: > testdir/sub1/empty2
ln testdir/a.txt testdir/already_hard.txt
ln -s a.txt testdir/symlink.txt

echo 'ДО (inode, число ссылок, путь)'
find testdir -type f -printf '%i %n %p\n' | sort -k3

echo; echo 'Пробный запуск (dry-run)'
./dedup --dry-run --verify testdir

echo; echo 'Боевой запуск'
./dedup --verify testdir

echo; echo 'ПОСЛЕ'
find testdir -type f -printf '%i %n %p\n' | sort -k3

echo; echo 'Проверки'
ia=$(stat -c %i testdir/a.txt)
test "$(stat -c %i testdir/sub1/b.txt)"        = "$ia"
test "$(stat -c %i testdir/sub2/c.txt)"        = "$ia"
test "$(stat -c %i testdir/already_hard.txt)"  = "$ia"
test "$(stat -c %h testdir/a.txt)"             -eq 4
test "$(stat -c %i testdir/empty1)"            = "$(stat -c %i testdir/sub1/empty2)"
test "$(stat -c %i testdir/unique.txt)"        != "$ia"
test -L testdir/symlink.txt
test "$(cat testdir/sub1/b.txt)"   = 'hello world'
test "$(cat testdir/unique.txt)"   = 'unique data'
