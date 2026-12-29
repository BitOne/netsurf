import sys,zlib,struct
d=open(sys.argv[1],'rb').read(); a=d.split(b'\n',1); w,h=map(int,a[0].split()[1:3]); p=a[1]
c=lambda t,b: struct.pack('>I',len(b))+t+b+struct.pack('>I',zlib.crc32(t+b))
open(sys.argv[2],'wb').write(b'\x89PNG\r\n\x1a\n'+c(b'IHDR',struct.pack('>IIBBBBB',w,h,8,2,0,0,0))+c(b'IDAT',zlib.compress(b''.join(b'\0'+p[y*w*3:y*w*3+w*3] for y in range(h))))+c(b'IEND',b''))
