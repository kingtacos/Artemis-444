"""Generate or check the 3:2 luma kernel. Run without flags to test."""
from math import pi, sin, floor
from pathlib import Path
import sys

shader = Path(__file__).resolve().parents[1] / 'app/src/streaming/video/deko3d/texture_fsh.glsl'
def sinc(x):
    return sin(pi*x)/(pi*x) if x else 1.
def window(x):
    return sinc(x)*sinc(x/3) if abs(x)<3 else 0.
def taps(phase):
    weights=[window((i-phase)/1.5) for i in range(-4,5)]
    return [w/sum(weights) for w in weights]

# Pair adjacent same-sign weights into one hardware bilinear lookup.
w=taps(.25)
pairs=[]
for group in [[-4,-3],[-2],[-1,0],[1],[2,3],[4]]:
    weight=sum(w[i+4] for i in group)
    pairs.append((sum(i*w[i+4] for i in group)/weight,weight))

code="""// BEGIN GENERATED LANCZOS3 (scripts/handheld_filter.py)
// Output centers alternate between phases 1/4 and 3/4. Reflect the
// second phase around the nearest integer texel. No per-pixel trig.
float sampleRow(vec2 center, float dx) {
    return """+"\n         + ".join(
    f"({weight:.10f}) * textureLod(plane0, center + vec2(dx * ({offset:.10f}), 0.0), 0.0).r"
    for offset,weight in pairs)+""";
}

float handheldY(vec2 uv) {
    const vec2 pixel = 1.0 / vec2(1920.0, 1080.0);
    vec2 p = uv * vec2(1920.0, 1080.0);
    vec2 center = (floor(p) + 0.5) * pixel;
    vec2 stepUV = sign(fract(p) - 0.5) * pixel;
    float y = """+"\n            + ".join(
    f"({weight:.10f}) * sampleRow(center + vec2(0.0, stepUV.y * ({offset:.10f})), stepUV.x)"
    for offset,weight in pairs)+""";
    // Bound ringing at high-contrast edges before RCAS. Leave two
    // luma codes of headroom to avoid flattening shallow gradients.
    float a = textureLod(plane0, center, 0.0).r;
    float b = textureLod(plane0, center + vec2(stepUV.x, 0.0), 0.0).r;
    float c = textureLod(plane0, center + vec2(0.0, stepUV.y), 0.0).r;
    float d = textureLod(plane0, center + stepUV, 0.0).r;
    return clamp(y, min(min(a,b),min(c,d)) - 2.0/255.0,
                    max(max(a,b),max(c,d)) + 2.0/255.0);
}
// END GENERATED LANCZOS3
"""
source=shader.read_text()
if '--write' in sys.argv:
    source=source.replace('void main()',code+'\nvoid main()') if '// BEGIN GENERATED' not in source else source[:source.index('// BEGIN GENERATED')]+code+source[source.index('// END GENERATED LANCZOS3')+len('// END GENERATED LANCZOS3\n'):]
    shader.write_text(source)
assert code in source
# Compare impulse response on both phases, including edge clamping.
for n in [1920,1080]:
    for out in range(2*n//3):
        p=(out+.5)*1.5
        phase=p-floor(p)-.5
        def ix(i):
            return min(n-1,max(0,floor(p)+i))
        ref={}; actual={}
        for i,v in enumerate(taps(phase)):
            j=ix(i-4);ref[j]=ref.get(j,0)+v
        for offset,weight in pairs:
            x=round(offset,10)*(1 if phase>0 else -1)
            for i in [floor(x),floor(x)+1]:
                j=ix(i);actual[j]=actual.get(j,0)+round(weight,10)*(1-abs(i-x))
        assert abs(sum(actual.values())-1)<1e-8
        assert all(abs(actual.get(i,0)-ref.get(i,0))<1e-8 for i in actual.keys()|ref.keys())
print('PASS: 2,000 positions, both phases, DC gain, edge clamps, generated shader')
