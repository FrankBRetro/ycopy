/* YCBATCH.REX - saves a pile of floppies as images, one after another.
   Copyright (c) 2026 Francis C Bullen. MIT licence (see LICENSE).

     RX YCBATCH C:\IMAGES GAMES MSA

   makes GAMES001.MSA, GAMES002.MSA... A name has up to 5 characters.
   YCopy does the same from its Batch window; this is a start for scripts
   that do something with each image too.                                */

parse arg folder name type .
if folder = '' then do; say 'RX YCBATCH folder [name] [ST|MSA]'; exit 5; end
if name = '' then name = 'DISK'
if type = '' then type = 'ST'
options results
options failat 21
if ~show('P', 'YCOPY.1') then do; say 'Start YCopy first.'; exit 20; end
address 'YCOPY.1'
'BATCH "'folder'"' name type
if rc > 0 then do; 'ERROR'; say result; exit 10; end
do disks = 1
    'BATCH'
    say 'Put in disk' disks', to be' result
    say 'Return to read it, Q to end:'
    parse upper pull answer
    if answer = 'Q' then leave
    'NEXT'
    code = rc
    if code >= 10 then do; 'ERROR'; say '  ' result; disks = disks - 1; iterate; end
    'LASTRESULT'; file = result
    'BADSECTORS'; bad = result
    say '  ' file
    if bad > 0 then say '  ' bad 'sectors could not be read'
    /* and here, for example:  'EXTRACT' file 'C:\WORK\DISK'disks */
end
say disks - 1 'disks saved'
