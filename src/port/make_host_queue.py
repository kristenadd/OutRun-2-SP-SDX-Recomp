#!/usr/bin/env python3
"""Make host_queue.inc for pgl_queue.c: for every host GL function in pgl_int.h's
table, a stand-in that queues the call for the driver's thread, and the case
that makes it there. The prototypes come from the NDK's GLES 3.2 header.

    make_host_queue.py <gl32.h> <out>"""
import re, sys, pathlib

HERE = pathlib.Path(__file__).resolve().parent
# pointers whose data goes along: bytes, from the arguments
COPY = {'Uniform1fv': 'count * 4', 'Uniform2fv': 'count * 8', 'Uniform4fv': 'count * 16', 'UniformMatrix3fv': 'count * 36',
        'UniformMatrix4fv': 'count * 64', 'VertexAttrib4fv': '16', 'TexParameterfv': 'pname == GL_TEXTURE_BORDER_COLOR ? 16 : 4',
        'DrawBuffers': 'n * 4', 'InvalidateFramebuffer': 'numAttachments * 4', 'DeleteTextures': 'n * 4', 'DeleteBuffers': 'n * 4',
        'DeleteFramebuffers': 'n * 4', 'BufferData': 'size', 'BufferSubData': 'size',
        'CompressedTexImage2D': 'imageSize', 'CompressedTexSubImage2D': 'imageSize'}
# pointers that are offsets into a buffer
VALUE = {'VertexAttribPointer', 'DrawElements'}
OWN = {'GenTextures', 'GenBuffers', 'BeginQuery', 'GetQueryObjectuiv', 'FenceSync', 'ClientWaitSync', 'DeleteSync'}   # written out in pgl_queue.c
# what gives back nothing but must be done before the caller goes on
WAIT = {'Finish', 'BufferStorageEXT'}


def main():
    head = open(sys.argv[1]).read()
    proto = {}
    for ret, name, args in re.findall(r'GL_APICALL\s+(.+?)\s*GL_APIENTRY\s+gl(\w+)\s*\(([^)]*)\)', head):
        a = []
        for x in args.split(','):
            x = x.strip()
            if x in ('void', ''): continue
            m = re.match(r'(.*?)(\w+)$', x)
            a.append((m[1].strip(), m[2]))
        proto[name] = (ret.strip(), a)
    proto['BufferStorageEXT'] = ('void', [('GLenum', 'target'), ('GLsizeiptr', 'size'), ('const void *', 'data'), ('GLbitfield', 'flags')])
    text = (HERE / 'pgl_int.h').read_text()
    i = text.index('#define PGL_HOST(X)')
    names = re.findall(r'\bX\((\w+)\)', text[i:text.index('struct PglHost {')])
    enum, stubs, cases, table = [], [], [], []
    for n in names:
        if n in ('X', 'n') or n not in proto: continue             # desktop GL only: its entry stays empty
        ret, args = proto[n]
        table.append(n)
        if n in OWN: continue
        enum.append('H_' + n)
        sig = ', '.join(f'{t} {v}' for t, v in args) or 'void'
        ptr = [v for t, v in args if '*' in t]
        fields = ' '.join(f'{t} {v};' for t, v in args) or 'int none;'
        stubs.append(f'typedef struct {{ {fields} }} A_{n};')
        call = f'R.{n}({", ".join("a->" + v for _, v in args)})'
        fill = ' '.join(f'a->{v} = {v};' for _, v in args)
        if ret == 'void' and n not in WAIT and (not ptr or n in VALUE):
            stubs.append(f'static void q_{n}({sig}) {{ A_{n} *a = put(H_{n}, sizeof *a); {fill} put_done(H_{n}); }}')
            cases.append(f'case H_{n}: {{ const A_{n} *a = p; (void)a; {call}; break; }}')
        elif ret == 'void' and n in COPY:
            d = ptr[-1]
            stubs.append(f'static void q_{n}({sig})\n{{\n    size_t bytes = {d} ? (size_t)({COPY[n]}) : 0;\n'
                         f'    if (bytes > COPY_MOST) {{ A_{n} b, *a = &b; {fill} wait_for(H_{n}, a); return; }}\n'
                         f'    A_{n} *a = put(H_{n}, sizeof *a + 8 + bytes); {fill}\n'
                         f'    if (bytes) a->{d} = memcpy((uint8_t *)a + ((sizeof *a + 7) & ~(size_t)7), {d}, bytes);\n    put_done(H_{n});\n}}')
            cases.append(f'case H_{n}: {{ const A_{n} *a = p; {call}; break; }}')
        elif ret == 'void':
            stubs.append(f'static void q_{n}({sig}) {{ A_{n} b, *a = &b; (void)a; {fill} wait_for(H_{n}, a); }}')
            cases.append(f'case H_{n}: {{ const A_{n} *a = p; (void)a; {call}; break; }}')
        else:
            stubs[-1] = f'typedef struct {{ {fields} {ret} back; }} A_{n};'
            stubs.append(f'static {ret} q_{n}({sig}) {{ A_{n} b, *a = &b; {fill} wait_for(H_{n}, a); return a->back; }}')
            cases.append(f'case H_{n}: {{ A_{n} *a = p; a->back = {call}; break; }}')
    out = ['/* made by make_host_queue.py */', '#ifdef HQ_ENUM', ' '.join(e + ',' for e in enum), '#endif',
           '#ifdef HQ_NAMES', ' '.join(f'"{e[2:]}",' for e in enum), '#endif',
           '#ifdef HQ_STUBS', *stubs, '#endif', '#ifdef HQ_CASES', *cases, '#endif',
           '#ifdef HQ_TABLE', *(f'if (R.{n}) G.{n} = q_{n};' for n in table), '#endif', '']
    p = pathlib.Path(sys.argv[2]); new = '\n'.join(out)
    p.parent.mkdir(parents=True, exist_ok=True)
    if not p.exists() or p.read_text() != new: p.write_text(new)


if __name__ == '__main__':
    main()
