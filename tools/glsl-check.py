import re, sys, glfw
from OpenGL.GL import *
src = open(sys.argv[1], encoding='utf8').read()
def grab(name):
    m = re.search(r'static const char\* ' + name + r' = R"\((.*?)\)";', src, re.S); return m.group(1)
prefix = "uniform mat4 CC_PMatrix;\nuniform mat4 CC_MVMatrix;\nuniform mat4 CC_MVPMatrix;\nuniform vec4 CC_Time;\nuniform vec4 CC_SinTime;\nuniform vec4 CC_CosTime;\nuniform vec4 CC_Random01;\n//CC INCLUDES END\n\n"
glfw.init(); glfw.window_hint(glfw.VISIBLE, glfw.FALSE)            # hidden: never shown, never focused
w = glfw.create_window(64, 64, "glsl-check", None, None); glfw.make_context_current(w)
print("GL", glGetString(GL_VERSION).decode(), "|", glGetString(GL_RENDERER).decode())
ok = True; shaders = []
for kind, name in [(GL_VERTEX_SHADER, 'kVsh'), (GL_FRAGMENT_SHADER, 'kFsh')]:
    sh = glCreateShader(kind); glShaderSource(sh, prefix + grab(name)); glCompileShader(sh)
    good = glGetShaderiv(sh, GL_COMPILE_STATUS); log = glGetShaderInfoLog(sh)
    print(name, "compile", "OK" if good else "FAILED", (log.decode() if isinstance(log, bytes) else log)[:1500]); ok &= bool(good); shaders.append(sh)
if ok:
    p = glCreateProgram(); [glAttachShader(p, s) for s in shaders]
    for i, a in enumerate(["a_position", "a_color", "a_texCoord"]): glBindAttribLocation(p, i, a)
    glLinkProgram(p); good = glGetProgramiv(p, GL_LINK_STATUS); print("link", "OK" if good else "FAILED", glGetProgramInfoLog(p)); ok &= bool(good)
    n = glGetProgramiv(p, GL_ACTIVE_UNIFORMS); print("active uniforms:", n)
glfw.destroy_window(w); glfw.terminate(); sys.exit(0 if ok else 1)
