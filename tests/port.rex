/* the port's commands, against tests/yhost
   Copyright (c) 2026 Francis C Bullen. MIT licence (see LICENSE). */
parse arg d .
options results
options failat 30
address 'YCOPY.1'
'VERSION'; say rc result
'STATUS'; say rc result
'DETECT'; say rc result
'READ "'d'/one two.st"'; say rc substr(result, length(d) + 1)
'READ "'d'/one two.st"'; say rc; 'ERROR'; say result
'OVERWRITE on'; say rc
'READ "'d'/one two.st"'; say rc
'CONVERT "'d'/one two.st"' d'/c.msa'; say rc
'MOUNT' d'/c.msa'; say rc result
'INFO'; say rc result
'LIST'; say rc (length(result) > 1000); parse var result first '0a'x .; say first
'EXTRACT' d'/x/y/z'; say rc result
'UNMOUNT'; say rc
'LIST'; say rc
'GEOMETRY'; say rc result
'GEOMETRY 80 18 2'; 'GEOMETRY'; say rc result
'GEOMETRY 80 99 2'; say rc
'GEOMETRY DD'; 'GEOMETRY'; say rc result
'FORMAT NEWDISK'; say rc
'GEOMETRY AUTO'; 'DETECT'; say rc result
'WRITE' d'/c.msa'; say rc
'COPY'; say rc; 'ERROR'; say result
'WORKDIR' d; say rc
'COPY A B'; say rc; 'ERROR'; say result
'BATCH' d 'games msa'; say rc; 'BATCH'; say rc substr(result, length(d) + 1)
'NEXT'; say rc substr(result, length(d) + 1)
'NEXT'; say rc substr(result, length(d) + 1)
'NUMBER'; say rc result
'STOP'; say rc
'BOIL'; say rc
'QUIT'; say rc
