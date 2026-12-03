#!/usr/bin/env python3
"""Independent PDF Ninja review fixtures, synthetic only; requires PyMuPDF.

Generate and validate inputs: python pdf_ninja_review_synthetic.py --output review-work
Optional actual application tests (after building the exact reviewed commit):
  python pdf_ninja_review_synthetic.py --output review-work --testtool <pdf-ninja-testtool>
Never commit the generated PDFs, jobs or screenshots. No real data is used.
"""
import argparse
import hashlib
import json
import math
from pathlib import Path
import random
import subprocess
import zlib
import fitz

MARK = b'SYNTHETIC_REVIEW_MARKER_8A7B'
PIXELS = random.Random(7821).randbytes(64 * 64)


def stream(data, entries=b''):
    return b'<< /Length %d ' % len(data) + entries + b' >>\nstream\n' + data + b'\nendstream'


def image(data, compressed=False):
    props = b'/Type /XObject /Subtype /Image /Width 64 /Height 64 /ColorSpace /DeviceGray /BitsPerComponent 8'
    return stream(zlib.compress(data), props + b' /Filter /FlateDecode') if compressed else stream(data, props)


def write_pdf(path, objects):
    buf = bytearray(b'%PDF-1.7\n%\xe2\xe3\xcf\xd3\n')
    offsets = [0]
    for i, body in enumerate(objects, 1):
        offsets.append(len(buf))
        buf.extend(f'{i} 0 obj\n'.encode() + body + b'\nendobj\n')
    pos = len(buf)
    buf.extend(f'xref\n0 {len(offsets)}\n0000000000 65535 f \n'.encode())
    for off in offsets[1:]:
        buf.extend(f'{off:010d} 00000 n \n'.encode())
    buf.extend(f'trailer\n<< /Size {len(offsets)} /Root 1 0 R >>\nstartxref\n{pos}\n%%EOF\n'.encode())
    path.write_bytes(buf)


def make(root):
    catalog = b'<< /Type /Catalog /Pages 2 0 R >>'
    font = b'<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>'
    # The same content stream is visible on the first page but cropped away on the second.
    common = b'BT /F1 14 Tf 30 300 Td (' + MARK + b') Tj ET\n0.4 g 30 40 60 20 re f\n'
    write_pdf(root/'shared-content.pdf', [catalog,
        b'<< /Type /Pages /Count 2 /Kids [3 0 R 4 0 R] /MediaBox [0 0 300 400] /Resources << /Font << /F1 5 0 R >> >> >>',
        b'<< /Type /Page /Parent 2 0 R /Contents 6 0 R >>',
        b'<< /Type /Page /Parent 2 0 R /CropBox [0 0 300 150] /Contents 6 0 R >>', font, stream(common)])
    # Inherited resources contain a bitmap that only page 1 paints.
    write_pdf(root/'inherited-image.pdf', [catalog,
        b'<< /Type /Pages /Count 2 /Kids [3 0 R 4 0 R] /MediaBox [0 0 300 400] /Resources << /XObject << /Im 5 0 R >> >> >>',
        b'<< /Type /Page /Parent 2 0 R /Contents 6 0 R >>',
        b'<< /Type /Page /Parent 2 0 R /Contents 7 0 R >>', image(PIXELS),
        stream(b'q 128 0 0 128 40 200 cm /Im Do Q\n'), stream(b'0.4 g 30 40 60 20 re f\n')])
    # Same decoded image, separate objects with different raw encodings; second is not painted.
    write_pdf(root/'different-encoding.pdf', [catalog,
        b'<< /Type /Pages /Count 2 /Kids [3 0 R 4 0 R] /MediaBox [0 0 300 400] >>',
        b'<< /Type /Page /Parent 2 0 R /Resources << /XObject << /Im 5 0 R >> >> /Contents 7 0 R >>',
        b'<< /Type /Page /Parent 2 0 R /Resources << /XObject << /Unused 6 0 R >> >> /Contents 8 0 R >>',
        image(PIXELS), image(PIXELS, True),
        stream(b'q 128 0 0 128 40 200 cm /Im Do Q\n'), stream(b'0.4 g 30 40 60 20 re f\n')])
    # Four rotations, nonzero/negative origins, crop box, UserUnit. Dark marker plus an independent gray mark.
    pages = [b'<< /Type /Page /Parent 2 0 R /MediaBox [-40 -20 260 380] /CropBox [-20 10 220 350] /UserUnit 1.25 /Rotate %d /Contents 7 0 R /Resources << >> >>' % q for q in (0,90,180,270)]
    write_pdf(root/'geometry.pdf', [catalog, b'<< /Type /Pages /Count 4 /Kids [3 0 R 4 0 R 5 0 R 6 0 R] >>', *pages,
        stream(b'0 g 25 105 65 35 re f\n0.5 g 130 200 40 30 re f\n')])
    for name in ('shared-content','inherited-image','different-encoding','geometry'):
        mask = [15,280,290,330] if name == 'shared-content' else [35,195,173,333]
        if name == 'geometry':
            plan = [{'source':0,'page':i,'rotate':0,'masks':[[20,100,100,150]]} for i in range(4)]
        else:
            plan = [{'source':0,'page':0,'rotate':0,'masks':[mask]}, {'source':0,'page':1,'rotate':0,'masks':[]}]
        job = {'sources':[name+'.pdf'],'pages':plan,'acceptShared':True,'overwrite':False,'minDpi':300,'maxDpi':300}
        (root/(name+'.json')).write_text(json.dumps(job, indent=2),encoding='utf-8')


def fixture_checks(root):
    with fitz.open(root/'shared-content.pdf') as doc:
        assert len(doc)==2 and MARK.decode() in doc[0].get_text()
        assert MARK.decode() not in doc[1].get_text()
        assert doc[0].get_contents()==doc[1].get_contents()==[6]
        assert MARK in doc.xref_stream(6)
        print('MEASURED input: shared content stream contains marker, visible/extractable text only on page 1; page 2 retains raw stream 6.')
    for name,refs in [('inherited-image',(5,5)),('different-encoding',(5,6))]:
        with fitz.open(root/(name+'.pdf')) as doc:
            assert len(doc[0].get_image_info())==1 and len(doc[1].get_image_info())==0
            assert doc[0].get_images(full=True)[0][0]==refs[0]
            assert doc[1].get_images(full=True)[0][0]==refs[1]
            assert doc.xref_stream(refs[0])==doc.xref_stream(refs[1])==PIXELS
            same_raw=doc.xref_stream_raw(refs[0])==doc.xref_stream_raw(refs[1])
            assert same_raw==(name=='inherited-image')
            print(f'MEASURED input: {name}: kept page paints zero images; original pixels are extractable via its resources; raw stream equality={same_raw}.')
    with fitz.open(root/'geometry.pdf') as doc:
        assert len(doc)==4 and [p.rotation for p in doc]==[0,90,180,270]
        for p in doc:
            pix=p.get_pixmap(colorspace=fitz.csGRAY)
            assert 0 in pix.samples and 255 in pix.samples
        print('MEASURED input: all four rotated, cropped, nonzero-origin UserUnit pages render using independent MuPDF.')


def leaked(doc, name):
    for i in range(1,doc.xref_length()):
        if name == 'shared-content' and MARK in doc.xref_object(i).encode('utf-8'):
            return True
        if doc.xref_is_stream(i):
            data=doc.xref_stream(i)
            if name=='shared-content' and MARK in data:
                return True
            if name in ('inherited-image','different-encoding') and data==PIXELS:
                return True
    return False


def verify_geometry(doc):
    assert len(doc)==4
    # The new image must cover the unrotated crop; verify every pixel of the mask independently.
    for i,p in enumerate(doc):
        assert p.rotation==i*90
        assert not p.get_text().strip()
        imgs=p.get_images(full=True)
        assert len(imgs)==1
        pix=fitz.Pixmap(doc,imgs[0][0])
        assert pix.alpha==0
        w,h=pix.width,pix.height
        # CropBox [-20,10,220,350]; x increases right, y increases up.
        x0=math.floor((20+20)/240*w); x1=math.ceil((100+20)/240*w)
        y0=math.floor((350-150)/340*h); y1=math.ceil((350-100)/340*h)
        data=pix.samples; n=pix.n
        for y in range(y0,y1):
            assert all(v==255 for v in data[(y*w+x0)*n:(y*w+x1)*n])
        assert min(data)<255 # separate gray rectangle must remain


def run_exports(root,testtool):
    failures=[]
    for name in ('shared-content','inherited-image','different-encoding','geometry'):
        source=root/(name+'.pdf'); digest=hashlib.sha256(source.read_bytes()).digest()
        target=root/(name+'-out.pdf')
        if target.exists():
            raise RuntimeError('Use a new empty review-work directory; output already exists.')
        analysis=subprocess.run([str(testtool),'analyze',name+'.json'],cwd=root,capture_output=True,text=True,timeout=120)
        print(name,'analysis',analysis.returncode,analysis.stdout.strip())
        result=subprocess.run([str(testtool),'export',name+'.json',target.name],cwd=root,capture_output=True,text=True,timeout=180)
        assert hashlib.sha256(source.read_bytes()).digest()==digest
        if result.returncode:
            if target.exists() or name=='geometry': failures.append(name+': unexpected export failure or target left behind')
            print(name,'refused or failed',result.returncode,result.stdout.strip(),result.stderr.strip());continue
        with fitz.open(target) as output,fitz.open(source) as original:
            if name=='geometry':
                try: verify_geometry(output)
                except AssertionError: failures.append(name+': geometry or mask check failed')
            else:
                if leaked(output,name): failures.append(name+': protected stream/pixels survive in output')
                if len(output)!=2 or output[1].get_pixmap().samples!=original[1].get_pixmap().samples:
                    failures.append(name+': kept page rendering changed')
        print(name,'exported; source hash unchanged')
    # Initial source overwrite must be refused even with overwrite requested.
    source=root/'geometry.pdf'; before=hashlib.sha256(source.read_bytes()).digest()
    job=json.loads((root/'geometry.json').read_text());job['overwrite']=True
    (root/'source-protection.json').write_text(json.dumps(job))
    r=subprocess.run([str(testtool),'export','source-protection.json',source.name],cwd=root,capture_output=True,text=True,timeout=120)
    if r.returncode==0 or hashlib.sha256(source.read_bytes()).digest()!=before:
        failures.append('original source overwrite not refused')
    print('Application test findings:',failures)
    return int(bool(failures))


def inspect_gui(root):
    """Inspect manually saved EXE outputs; a missing file is not a pass."""
    failures=[]; tested=0
    for name in ('shared-content','inherited-image','different-encoding','geometry'):
        target=root/(name+'-out.pdf')
        if not target.is_file():
            print('NOT MEASURED:',name,'no output available (record any refusal separately)');continue
        tested+=1
        try:
            with fitz.open(target) as output,fitz.open(root/(name+'.pdf')) as original:
                if name=='geometry': verify_geometry(output)
                else:
                    assert not leaked(output,name), 'protected data still extractable'
                    assert len(output)==2 and output[1].get_pixmap().samples==original[1].get_pixmap().samples, 'kept page changed'
            print('MEASURED:',name,'export checks passed')
        except Exception as e:
            failures.append((name,str(e)));print('MEASURED:',name,'FAILED',str(e))
    print('Checked existing outputs:',tested,'failures:',failures)
    return int(bool(failures))

def main():
    ap=argparse.ArgumentParser();ap.add_argument('--output',type=Path,required=True);ap.add_argument('--testtool',type=Path);ap.add_argument('--inspect-existing',action='store_true')
    args=ap.parse_args();root=args.output.resolve();root.mkdir(parents=True,exist_ok=True)
    print(f'PyMuPDF {fitz.VersionBind}; MuPDF {fitz.VersionFitz}')
    if args.inspect_existing:
        fixture_checks(root)
        return inspect_gui(root)
    make(root);fixture_checks(root)
    if args.testtool:
        return run_exports(root,args.testtool.resolve())
    print('NOT MEASURED: PDF Ninja export and GUI; only generated source fixture properties were checked.')
    return 0

if __name__=='__main__':
    raise SystemExit(main())
