"""Exercise the actual timed/live parser and Xbox report axis bytes."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

source = (Path(sys.argv[1]) / 'src/usb/usb_gamepad.c').read_text()
production = source[source.index('#define PAD_SCRIPT_MAX'):source.index('\nint usb_gamepad_connected')]
prefix = r'''
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#undef NDEBUG
#include <assert.h>
#define USB_GAMEPADS 2
static unsigned long clock_ms=1000;
static unsigned long GetTickCount(void){return clock_ms;}
'''
test = r'''
static int axis(const uint8_t *out,int p){return (int16_t)(out[p]|((uint16_t)out[p+1]<<8));}
int main(int argc,char **argv){
    assert(argc==2);
    uint8_t out[20]={0};
    setenv("RECOMP_PAD_SCRIPT","0:lsu+rsl+rsu+rt:10,10:lsl+rsr+rsd+a:10",1);
    pad_script(0,out);
    assert(axis(out,12)==0 && axis(out,14)==32767);
    assert(axis(out,16)==-32767 && axis(out,18)==32767 && out[11]==255);
    memset(out,0,sizeof out);clock_ms=1010;pad_script(0,out);
    assert(axis(out,12)==-32767 && axis(out,14)==0);
    assert(axis(out,16)==32767 && axis(out,18)==-32767 && out[4]==255);
    memset(out,0,sizeof out);clock_ms=1020;pad_script(0,out);
    for(int i=0;i<20;i++)assert(out[i]==0); /* releases at exact hold boundary */
    setenv("RECOMP_PAD2_SCRIPT","0:lsr+lsd+rsl+rsd:10",1);
    clock_ms=1000;pad_script(1,out);
    assert(axis(out,12)==32767 && axis(out,14)==-32767);
    assert(axis(out,16)==-32767 && axis(out,18)==-32767);
    /* Run live parsing in a fresh process so its one-time file open is real. */
    FILE *f=fopen(argv[1],"w");assert(f);fputs("rsl+rsu:10\n",f);fclose(f);
    return 0;
}
'''
# Separate executable entry for the production live path (same parser/report).
live = r'''
int main(int argc,char **argv){
    assert(argc==2);uint8_t out[20]={0};
    unsetenv("RECOMP_PAD_SCRIPT");setenv("RECOMP_PAD_LIVE",argv[1],1);
    pad_script(0,out);
    assert((int16_t)(out[16]|((uint16_t)out[17]<<8))==-32767);
    assert((int16_t)(out[18]|((uint16_t)out[19]<<8))==32767);
    assert(!out[12]&&!out[13]&&!out[14]&&!out[15]);
    memset(out,0,sizeof out);clock_ms+=10;pad_script(0,out);
    for(int i=0;i<20;i++)assert(out[i]==0);
    puts("timed/live right-stick axes and existing controls PASS");return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='black-pad-script-') as tmp:
    path=Path(tmp)
    for name,body in [('timed',test),('live',live)]:
        (path/f'{name}.c').write_text(prefix+production+body)
        subprocess.run([os.environ.get('CC','cc'),'-std=c11','-Wall','-Wextra',
                        '-Werror','-Wno-missing-field-initializers',str(path/f'{name}.c'),
                        '-o',str(path/name)],check=True)
        subprocess.run([str(path/name),str(path/'steps.txt')],check=True)
