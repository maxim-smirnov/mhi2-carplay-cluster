#!/usr/bin/env python3
"""Pinned FAAD2, AAC-LC only, for the TT's wireless receiver. Same shape as build_opus.py."""
import fcntl,hashlib,json,os,subprocess,tarfile,urllib.request
from pathlib import Path

ROOT=Path(__file__).resolve().parents[2]
OUT=ROOT/'build/wireless-codecs'
VERSION='2.11.4'
SHA256='ee479ccbae4a8387ab696e6f21a481bd83fe3881471cafa81b4ae59d7d3aed43'
URL=f'https://codeload.github.com/knik0/faad2/tar.gz/refs/tags/{VERSION}'
FLAGS=('-O2 -fPIC -fvisibility=hidden -marm -mfpu=neon -mfloat-abi=softfp -mno-unaligned-access '
       '-ffunction-sections -fdata-sections')
DEFINES=('-DLC_ONLY_DECODER -DDISABLE_SBR -DHAVE_INTTYPES_H=1 -DHAVE_MEMCPY=1 -DHAVE_STRING_H=1 '
         '-DHAVE_STRINGS_H=1 -DHAVE_SYS_STAT_H=1 -DHAVE_SYS_TYPES_H=1 -DHAVE_LRINTF=1 '
         f'-DPACKAGE_VERSION=\\"{VERSION}\\"')

def fetch():
    """The checked source tree; the host tests build from it too."""
    OUT.mkdir(parents=True,exist_ok=True)
    archive=OUT/f'faad2-{VERSION}.tar.gz'
    if not archive.exists():
        temporary=archive.with_suffix('.download')
        with urllib.request.urlopen(URL,timeout=60) as response:temporary.write_bytes(response.read(20*1024*1024))
        temporary.replace(archive)
    if hashlib.sha256(archive.read_bytes()).hexdigest()!=SHA256:raise RuntimeError('FAAD2 source SHA-256 mismatch')
    source=OUT/f'faad2-{VERSION}'
    if not source.exists():
        with tarfile.open(archive) as t:t.extractall(OUT,filter='data')
    return source

def build():
    source=fetch()
    variant=os.environ.get('QNX_TOOLCHAIN_VARIANT','latest')
    if variant not in ('latest','4.9','8.5'):raise ValueError('invalid QNX toolchain variant')
    image=f'qnx65-armv7-toolchain:{variant}'
    image_id=subprocess.check_output(['docker','image','inspect','--format','{{.Id}}',image],text=True).strip()
    record={'version':VERSION,'source_sha256':SHA256,'toolchain':variant,'image_id':image_id,
            'flags':FLAGS+' '+DEFINES}
    target=OUT/'faad-qnx';stamp=target/'receipt.json';library=target/'libfaad.a'
    if stamp.exists() and library.exists():
        cached=json.loads(stamp.read_text());digest=cached.pop('library_sha256',None)
        if cached==record and digest==hashlib.sha256(library.read_bytes()).hexdigest():
            print('Pinned QNX FAAD2 cached');return
    target.mkdir(exist_ok=True)
    for old in list(target.glob('*.o'))+[library]:old.unlink(missing_ok=True)
    command=f'''export PATH=/opt/qnx650/host/linux/x86/usr/bin:$PATH
export QNX_HOST=/opt/qnx650/host/linux/x86 QNX_TARGET=/opt/qnx650/target/qnx6
ls ../{source.name}/libfaad/*.c | xargs -P4 -n4 arm-unknown-nto-qnx6.5.0eabi-gcc -std=gnu99 -c {FLAGS} {DEFINES} -I../{source.name}/include -I../{source.name}/libfaad
arm-unknown-nto-qnx6.5.0eabi-ar rcs libfaad.a *.o
'''
    subprocess.run(['docker','run','--rm','--pull=never','--platform=linux/amd64','-v',f'{ROOT}:/src','-w','/src/build/wireless-codecs/faad-qnx',image,'bash','-ec',command],check=True)
    if not library.exists():raise RuntimeError('QNX FAAD2 static library missing')
    record['library_sha256']=hashlib.sha256(library.read_bytes()).hexdigest()
    stamp.write_text(json.dumps(record,indent=2)+'\n')
    print('Built pinned QNX FAAD2',library)

def main():
    OUT.mkdir(parents=True,exist_ok=True)
    with (OUT/'.faad-build.lock').open('a') as lock:
        fcntl.flock(lock,fcntl.LOCK_EX)
        build()

if __name__=='__main__':main()
