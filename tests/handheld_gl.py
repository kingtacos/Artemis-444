"""Render the real GLSL with ModernGL/EGL. Test full frames against a CPU oracle."""
import math
from pathlib import Path
import struct
import moderngl as gl

ctx = gl.create_standalone_context(backend="egl", require=460)
shader = Path(__file__).resolve().parents[1]/"app/src/streaming/video/deko3d/texture_fsh.glsl"
p = ctx.program(vertex_shader="""#version 460
layout(location=0) out vec2 uv;
void main(){
    uv=vec2((gl_VertexID << 1)&2,gl_VertexID&2);
    gl_Position=vec4(uv*2.-1.,0.,1.);
}""", fragment_shader=shader.read_text())
quad = ctx.vertex_array(p, [])
target = ctx.simple_framebuffer((1280,720),components=4)
target.use()
# Slanted edges, fine texture and near-black gradients.
luma=bytes((x*13+y*19+(x//67)*73+(y//57)*91)%256 if y>=360 else (x//12+y//30)%64 for y in range(1080) for x in range(1920))
a=ctx.texture((1920,1080),1,luma)
b=ctx.texture((960,540),2,bytes((80,172))*(960*540))
for unit,tex in enumerate([a,b]):
    tex.repeat_x=tex.repeat_y=False
    tex.filter=(gl.LINEAR,gl.LINEAR)
    tex.use(unit)
uniform=ctx.buffer(reserve=96)
uniform.bind_to_uniform_block(0)
def render(mode):
    uniform.write(struct.pack('24f',1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,0,0,0,1,1,0,mode,0,0))
    quad.render(vertices=3)
    return target.read(components=3)
stock=render(0)
result=render(1)
assert stock!=result and stock==render(0)
assert stock[1::3]==result[1::3] and stock[2::3]==result[2::3]
def pixel(i,j):
    return luma[min(1079,max(0,j))*1920+min(1919,max(0,i))]
def axis(i):
    pos=(i+.5)*1.5-.5
    def sinc(x):
        return math.sin(math.pi*x)/(math.pi*x) if x else 1
    w={}
    for tap in range(math.ceil(pos-4.5),math.floor(pos+4.5)+1):
        x=(tap-pos)/1.5
        w[tap]=sinc(x)*sinc(x/3)
    return [(k,v/sum(w.values())) for k,v in w.items()]
errors=[]
for y in [*range(0,720,13),718,719]:
    for x in [*range(0,1280,17),1278,1279]:
        raw=sum(pixel(i,j)*u*v for i,u in axis(x) for j,v in axis(y))
        center=[pixel(i,j) for i in [x*3//2,x*3//2+1] for j in [y*3//2,y*3//2+1]]
        expected=max(min(center)-2,min(max(center)+2,raw))
        errors.append(abs(result[3*(y*1280+x)]-expected))
print(ctx.info["GL_RENDERER"],len(errors),"points, mean and max luma error",sum(errors)/len(errors),max(errors))
assert max(errors)<3 and sum(errors)/len(errors)<0.8
