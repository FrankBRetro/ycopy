/* YCEXTR.REX - the files out of a folder of disk images, with YCopy.
   Copyright (c) 2026 Francis C Bullen. MIT licence (see LICENSE).

     RX YCEXTR C:\IMAGES D:\WORK

   Mounts each .ST and .MSA image in the first folder in turn. When it is
   a TOS disk, its files and folders go into a folder with the image's
   name in the second one: D:\WORK\GAMES1 for GAMES1.ST. Other disks
   (demos and games with their own loaders) are listed and left alone.   */

ycopy = 'C:\APPS\YCOPY\YCOPY.PRG'       /* started when it isn't running */

parse arg images work .
if images = '' | work = '' then do
    say 'RX YCEXTR images-folder working-folder'
    exit 5
end
options results
options failat 21
sep = '\'
if pos('/', images) > 0 then sep = '/'
if right(images, 1) = sep & length(images) > 3 then images = left(images, length(images) - 1)
if right(work, 1) = sep & length(work) > 3 then work = left(work, length(work) - 1)
if ~start() then exit 20

address 'YCOPY.1'
'DIR "'images'"'
if rc > 0 then do; call why images; exit 10; end
list = result
total = 0
rest = list
do while rest ~= ''
    parse var rest name '0a'x rest
    total = total + 1
end
if total = 0 then do; say 'No .ST or .MSA images in' images; exit 5; end

done = 0; other = 0; failed = 0
do i = 1 while list ~= ''
    parse var list name '0a'x list
    call progress i - 1, total, name
    'MOUNT "'path(images, name)'"'
    if rc > 0 then do; call why name; failed = failed + 1; iterate; end
    parse var result type tracks sectors sides density system label
    if system ~= 'TOS' then do
        say name': not a TOS disk ('tracks 'tracks,' sectors 'sectors,' sides 'side(s))'
        other = other + 1
        iterate
    end
    into = newfolder(name)
    'EXTRACT "'into'"'
    code = rc
    if code >= 10 then do; call why name; failed = failed + 1; iterate; end
    'LASTRESULT'
    parse var result files folders skipped .
    say name '->' into':' files 'file(s),' folders 'folder(s)'
    if skipped > 0 then say '   ' skipped 'damaged or left out'
    done = done + 1
end
'UNMOUNT'
call progress total, total, 'Done'
say done 'extracted,' other 'not TOS disks,' failed 'failed'
if failed > 0 then exit 5
exit 0

/* is YCopy there? */
start:
    if show('P', 'YCOPY.1') then return 1
    address command 'RUN' ycopy
    do 40 until show('P', 'YCOPY.1'); call delay 25; end
    if show('P', 'YCOPY.1') then return 1
    say 'YCopy could not be started: change its path at the top of YCEXTR.REX,'
    say 'and check that REXXD is running.'
    return 0

why:
    parse arg what
    'ERROR'
    say what':' result
    return

path: procedure expose sep
    parse arg dir, file
    if right(dir, 1) = sep then return dir || file
    return dir || sep || file

/* a folder for this image that isn't there yet: 8 characters that every
   file system takes; GAMES1, then GAMES1_2, GAMES1_3... */
newfolder: procedure expose sep work
    parse upper arg file
    dot = lastpos('.', file)
    if dot > 1 then file = left(file, dot - 1)
    base = ''
    do k = 1 to length(file)
        c = substr(file, k, 1)
        if pos(c, 'ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-') > 0 then base = base || c
    end
    if base = '' then base = 'DISK'
    base = left(base, min(8, length(base)))
    try = base
    do n = 2 while exists(path(work, try))
        try = left(base, min(length(base), 7 - length(n))) || '_' || n
    end
    return path(work, try)
