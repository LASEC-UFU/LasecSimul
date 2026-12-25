"""Check a restricted scalar/read-only helper subset for ARM field reordering.
This does not validate ARM instruction semantics or accept a native recipe.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys
import zipfile
import pycparser
from pycparser import c_ast,c_parser
from native_packet_sdk import save,sha
from verify_decoder_reordering import check_blocks


PREAMBLE = 'typedef unsigned int uint32_t; typedef int int32_t; typedef struct { int condexec_mask; } DisasContext;\n'
BITOPS = {'extract32','sextract32','deposit32'}
SCALAR_TYPES = {'int','uint32_t','int32_t'}


def remove_comments(text):
    # Restricted reviewed helper bodies contain no strings or characters.
    assert '"' not in text and "'" not in re.sub(r'/\*.*?\*/','',text,flags=re.S)
    return re.sub(r'/\*.*?\*/|//[^\n]*','',text,flags=re.S)


def definition(text,name):
    pattern = re.compile(r'^static\s+(?:inline\s+)?(?:int|int32_t|uint32_t)\s+'+re.escape(name)+r'\s*\([^;{}]*\)\s*\{',re.M)
    matches = list(pattern.finditer(text))
    assert len(matches)==1,('helper definition must be unique',name,len(matches))
    match = matches[0]
    # Balance braces after removing comments, retaining original byte/line
    # offsets. No literals occur in this restricted set.
    rest = text[match.end():]
    depth,end = 1,match.end()
    for i,ch in enumerate(rest):
        depth += (ch=='{')-(ch=='}')
        if not depth:
            end = match.end()+i+1
            break
    assert not depth,'unclosed helper'
    return text[match.start():end],text[:match.start()].count('\n')+1


def integer(node):
    if isinstance(node,c_ast.Constant) and node.type=='int':
        return int(re.sub(r'[uUlL]+$','',node.value),0)
    if isinstance(node,c_ast.UnaryOp) and node.op in ('+','-'):
        value = integer(node.expr)
        return value if node.op=='+' else -value
    if isinstance(node,c_ast.BinaryOp) and node.op in ('+','-','*'):
        left,right = integer(node.left),integer(node.right)
        return left+right if node.op=='+' else left-right if node.op=='-' else left*right
    raise AssertionError('bitfield bounds are not compile-time integers')


def bitfield_bounds(node):
    args = node.args.exprs
    assert len(args)==(4 if node.name.name=='deposit32' else 3)
    start,length = integer(args[1]),integer(args[2])
    assert 0<=start<32 and 0<length<=32-start,'invalid bitfield bounds'


class Calls(c_ast.NodeVisitor):
    def __init__(self):
        self.calls = []

    def visit_FuncCall(self,node):
        assert isinstance(node.name,c_ast.ID),'indirect helper call'
        self.calls.append(node)
        if node.args:
            self.visit(node.args)


def check_helper(text,name,allowed):
    tree = c_parser.CParser().parse(PREAMBLE+remove_comments(text))
    function = tree.ext[-1]
    assert isinstance(function,c_ast.FuncDef) and function.decl.name==name
    parameters = function.decl.type.args.params
    scalar,context = set(),set()
    context_indices = []
    for index,parameter in enumerate(parameters):
        kind = parameter.type
        if isinstance(kind,c_ast.PtrDecl):
            assert isinstance(kind.type,c_ast.TypeDecl) and kind.type.type.names==['DisasContext']
            assert not kind.quals and not kind.type.quals
            context.add(parameter.name)
            context_indices.append(index)
        else:
            assert isinstance(kind,c_ast.TypeDecl) and len(kind.type.names)==1 and kind.type.names[0] in SCALAR_TYPES
            assert not kind.quals
            scalar.add(parameter.name)

    class Locals(c_ast.NodeVisitor):
        def visit_Decl(self,node):
            assert isinstance(node.type,c_ast.TypeDecl) and len(node.type.type.names)==1 and node.type.type.names[0] in SCALAR_TYPES
            assert not node.type.quals,'volatile or qualified local'
            scalar.add(node.name)

    Locals().visit(function.body)
    reads,calls = set(),[]

    def walk(node):
        if node is None:
            return
        if isinstance(node,c_ast.ID):
            assert node.name in scalar|{'MO_32'},('unreviewed global or pointer read',node.name)
        elif isinstance(node,c_ast.Constant):
            assert node.type in ('int','unsigned int'),node.type
        elif isinstance(node,c_ast.StructRef):
            assert node.type=='->' and isinstance(node.name,c_ast.ID) and node.name.name in context
            assert isinstance(node.field,c_ast.ID) and node.field.name=='condexec_mask'
            reads.add('DisasContext.condexec_mask')
        elif isinstance(node,c_ast.Assignment):
            assert isinstance(node.lvalue,c_ast.ID) and node.lvalue.name in scalar,'nonlocal helper write'
            walk(node.rvalue)
        elif isinstance(node,c_ast.UnaryOp):
            assert node.op in ('+','-','!','~'),'pointer/side-effect unary operation'
            walk(node.expr)
        elif isinstance(node,c_ast.FuncCall):
            assert isinstance(node.name,c_ast.ID) and node.name.name in allowed|{'assert'},'unreviewed call'
            calls.append(node.name.name)
            if node.name.name in BITOPS:
                bitfield_bounds(node)
            for argument in node.args.exprs if node.args else []:
                if isinstance(argument,c_ast.ID) and argument.name in context:
                    continue
                walk(argument)
        elif isinstance(node,c_ast.Decl):
            walk(node.init)
        elif isinstance(node,c_ast.Cast):
            assert isinstance(node.to_type.type,c_ast.TypeDecl) and len(node.to_type.type.type.names)==1
            assert node.to_type.type.type.names[0] in SCALAR_TYPES and not node.to_type.type.quals
            walk(node.expr)
        elif isinstance(node,(c_ast.Compound,c_ast.Return,c_ast.BinaryOp,c_ast.TernaryOp,c_ast.Switch,c_ast.Case,c_ast.Default,c_ast.Break)):
            for _,child in node.children():
                walk(child)
        else:
            raise AssertionError('unsupported helper AST node: '+type(node).__name__)

    walk(function.body)
    assert 'assert' not in calls or name in BITOPS,'unreviewed assertion helper'
    return dict(name=name,localScalarWritesOnly=True,contextReads=sorted(reads),calls=sorted(set(calls)),
        parameterCount=len(parameters),contextParameterIndices=context_indices)


def pure_expression(node,members,helper_signatures):
    if isinstance(node,c_ast.ID):
        assert node.name=='insn','unbound scalar/global expression read'
    elif isinstance(node,c_ast.Constant):
        assert node.type in ('int','unsigned int')
    elif isinstance(node,c_ast.StructRef):
        def member(n):
            if isinstance(n,c_ast.ID):
                return n.name
            assert isinstance(n,c_ast.StructRef) and isinstance(n.field,c_ast.ID)
            return member(n.name)+n.type+n.field.name
        assert member(node) in members,'unbound expression member'
    elif isinstance(node,c_ast.FuncCall):
        assert isinstance(node.name,c_ast.ID) and node.name.name in helper_signatures
        signature = helper_signatures[node.name.name]
        args = node.args.exprs if node.args else []
        assert len(args)==signature['parameterCount']
        for index,argument in enumerate(args):
            if index in signature['contextParameterIndices']:
                assert isinstance(argument,c_ast.ID) and argument.name=='ctx'
            else:
                pure_expression(argument,members,helper_signatures)
    elif isinstance(node,c_ast.UnaryOp):
        assert node.op in ('+','-','!','~'),'side-effect expression'
        pure_expression(node.expr,members,helper_signatures)
    elif isinstance(node,(c_ast.BinaryOp,c_ast.TernaryOp)):
        for _,child in node.children():
            pure_expression(child,members,helper_signatures)
    elif isinstance(node,c_ast.Cast):
        assert isinstance(node.to_type.type,c_ast.TypeDecl) and len(node.to_type.type.type.names)==1
        assert node.to_type.type.type.names[0] in SCALAR_TYPES and not node.to_type.type.quals
        pure_expression(node.expr,members,helper_signatures)
    else:
        raise AssertionError('unsupported expression node: '+type(node).__name__)


def plain_generated_fields(text):
    # The only preprocessing directives in these eight files control compiler
    # diagnostics; reject new directives instead of discarding arbitrary C.
    text = text.replace('\r\n','\n')
    directives = [line for line in text.splitlines() if line.startswith('#')]
    allowed = ['#pragma GCC diagnostic push','#pragma GCC diagnostic ignored "-Wredundant-decls"',
        '#ifdef __clang__','#  pragma GCC diagnostic ignored "-Wtypedef-redefinition"','#endif','#pragma GCC diagnostic pop']
    assert not directives or directives==allowed,'unreviewed decoder directives'
    if directives:
        assert '#ifdef __clang__\n#  pragma GCC diagnostic ignored "-Wtypedef-redefinition"\n#endif' in text
    text = re.sub(r'^#.*$','',text,flags=re.M)
    text = re.sub(r'/\*.*?\*/|//[^\n]*','',text,flags=re.S)
    declarations = list(re.finditer(r'typedef\s+struct\s*\{[^{}]*\}\s*[A-Za-z_][A-Za-z_0-9]*\s*;',text))
    assert len(declarations)==len(re.findall(r'\bstruct\b',text)),'unaccounted generated struct'
    tree = c_parser.CParser().parse(PREAMBLE+'typedef int bool;\n'+'\n'.join(m.group() for m in declarations))

    class Fields(c_ast.NodeVisitor):
        def __init__(self):
            self.fields = 0

        def visit_Struct(self,node):
            for declaration in node.decls or []:
                assert isinstance(declaration.type,c_ast.TypeDecl) and isinstance(declaration.type.type,c_ast.IdentifierType)
                assert declaration.type.type.names==['int'] and not declaration.type.quals and declaration.bitsize is None,'non-plain decoded field'
                self.fields += 1

    visitor = Fields()
    # Exclude the synthetic DisasContext declaration from the actual counts.
    for declaration in tree.ext[4:]:
        visitor.visit(declaration)
    return visitor.fields


def main():
    if not __debug__:
        raise SystemExit('verification requires Python without -O')
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('structure','native','evidence','output'):
        p.add_argument('--'+name,type=Path,required=True)
    a = p.parse_args()
    structure = json.loads((a.structure/'report.json').read_text())
    assert structure['passed'] and structure['structuralReorderingVerified']
    native = json.loads(a.native.read_text())
    with zipfile.ZipFile(a.evidence) as z:
        assert z.read('reports/native.json')==a.native.read_bytes()
    for name,digest in structure['inputs'].items():
        assert sha(name)==digest,name
    out = a.output.resolve()
    out.mkdir(parents=True,exist_ok=False)
    source = a.native.resolve().parent/'source/native/src-module'
    inputs = {str(p.resolve()):sha(p) for p in (Path(__file__),a.structure/'report.json',a.native,a.evidence)}
    helpers = set(structure['helpers'])
    memop = source/'include/exec/memop.h'
    assert native['sourceHashes'][str(memop)]==sha(memop)
    assert len(re.findall(r'^\s*MO_32\s*=\s*2,\s*$',memop.read_text(),re.M))==1
    inputs[str(memop)] = sha(memop)
    paths = [source/'target/arm/tcg/translate.h',source/'target/arm/tcg/translate.c',
        source/'target/arm/tcg/translate-mve.c',source/'include/qemu/bitops.h']
    results = []
    for path in paths:
        assert native['sourceHashes'][str(path)]==sha(path),path
        inputs[str(path)] = sha(path)
    for helper in sorted(helpers):
        definitions = []
        for path in paths:
            text = path.read_text()
            if re.search(r'^static\s+(?:inline\s+)?(?:int|int32_t|uint32_t)\s+'+re.escape(helper)+r'\s*\(',text,re.M):
                body,line = definition(text,helper)
                definitions.append((path,body,line))
        assert len(definitions)==1,helper
        path,body,line = definitions[0]
        certificate = check_helper(body,helper,helpers)
        certificate.update(source=str(path),sourceSha256=sha(path),line=line,
            definitionSha256=hashlib.sha256(body.encode()).hexdigest())
        results.append(certificate)
    assert any(r['contextReads']==['DisasContext.condexec_mask'] for r in results)
    header = paths[0].read_text()
    assert len(re.findall(r'^\s*int condexec_mask;',header,re.M))==1
    # No source calls another context-reading/helper-mutating function.
    assert all(set(r['calls'])<=BITOPS|{'assert'} for r in results)
    signatures = {row['name']:row for row in results}
    probe_report_file = next(Path(n) for n in structure['inputs'] if Path(n).parent.name.startswith('lqemu-decoder-order-') and Path(n).name=='report.json')
    probe = json.loads(probe_report_file.read_text())
    expression_count,bitfield_count = 0,0
    decoded_fields = 0
    for row in structure['decoders']:
        generated = a.structure/'source/native/out-module'/row['output']
        blocks = json.loads(Path(row['blockMetadata']).read_text())
        assert sha(row['blockMetadata'])==row['blockMetadataSha256']
        raw = generated.read_bytes()
        probe_name = str(probe_report_file.parent/'source/native/out-module'/row['output'])
        assert sha(generated)==probe['canonicalDecoderHashes'][probe_name]
        original = a.native.resolve().parent/'source/native/out-module'/row['output']
        assert sha(original)==native['sourceHashes'][str(original)]
        inputs[str(original)] = sha(original)
        assert check_blocks(original.read_bytes(),raw,blocks)==row['certificate']
        decoded_fields += plain_generated_fields(raw.decode())
        for block in blocks:
            for match in re.finditer(rb' = ([^\r\n]+);\r?\n',raw[block['start']:block['end']]):
                expression_count += 1
                expression = c_parser.CParser().parse(PREAMBLE+'int expression(void) { return '+match[1].decode()+'; }')
                value = expression.ext[-1].body.block_items[0].expr
                pure_expression(value,set(block['lvalues'].values()),signatures)
                visitor = Calls()
                visitor.visit(expression)
                for call in visitor.calls:
                    assert call.name.name in helpers,'unbound expression helper'
                    if call.name.name in BITOPS:
                        bitfield_bounds(call)
                        bitfield_count += 1
    assert expression_count==1194
    controls = []
    rejected = {
        'context-write':'static int bad(DisasContext *s, int x) { s->condexec_mask = x; return x; }',
        'global-read':'static int bad(DisasContext *s, int x) { return global_value; }',
        'unreviewed-call':'static int bad(DisasContext *s, int x) { return external_call(x); }',
        'pointer-dereference':'static int bad(DisasContext *s, int x) { return *s; }',
        'invalid-bitfield':'static int bad(DisasContext *s, int x) { return extract32(x,31,2); }',
    }
    for name,text in rejected.items():
        try:
            check_helper(text,'bad',helpers)
        except AssertionError:
            controls.append(dict(name=name,rejected=True))
        else:
            raise AssertionError('negative control accepted: '+name)
    for name,expression in {'expression-write':'insn++','expression-global':'global_value',
        'expression-indirect-member':'ctx->condexec_mask','expression-unknown-call':'external_call(insn)'}.items():
        tree = c_parser.CParser().parse(PREAMBLE+'int expression(void) { return '+expression+'; }')
        try:
            pure_expression(tree.ext[-1].body.block_items[0].expr,{'a->field'},signatures)
        except AssertionError:
            controls.append(dict(name=name,rejected=True))
        else:
            raise AssertionError('expression control accepted: '+name)
    parser_root = Path(pycparser.__file__).parent
    parser_files = {str(p.resolve()):sha(p) for p in parser_root.rglob('*.py')}
    inputs.update(parser_files)
    for name,digest in inputs.items():
        assert sha(name)==digest,name
    save(out/'report.json',dict(passed=True,inputs=inputs,helpers=results,negativeControls=controls,
        parserVersion=pycparser.__version__,parserFiles=len(parser_files),expressionsChecked=expression_count,
        generatedStructFieldsChecked=decoded_fields,expressionSideEffectsRejected=True,
        directBitfieldCallsBoundsChecked=bitfield_count,readOnlyContextMember='DisasContext.condexec_mask',
        helperSideEffectCheckPassed=True,definedInputCBehaviorOnly=True,allArmInstructionsValidated=False,
        recipeAccepted=False,fullAuditComplete=False))
    print(json.dumps(dict(passed=True,helpers=len(results),expressions=expression_count,bitfieldCalls=bitfield_count,negativeControls=len(controls))),flush=True)


if __name__ == '__main__':
    main()
