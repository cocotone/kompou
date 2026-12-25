#!/bin/sh
# A Linux package with kompou-gui (the -gui tar.gz, the .deb or the .rpm of package.mjs), on the system it is used on
# (release-linux.yml: linux-gui on Ubuntu 22.04, linux-deb on Ubuntu 24.04 / 26.04 and Debian 12 / 13, linux-rpm on
# Fedora 44 / 45): every
# library of kompou and kompou-gui resolves (GTK and WebKitGTK are the system's), kompou prints its version and builds
# examples/hello with the esbuild next to it, and kompou-gui, started on the hello definition, is still running after a
# while and has drawn its page: the window's pixels are captured (X11) and must have many colours (a page WebKitGTK
# failed to draw is one flat colour). The capture is written as a PPM image for a look.
#
#   sh porting/linux/common/check-gui.sh <folder of kompou, kompou-gui, esbuild> <examples/hello/> [<capture.ppm>]
#
# Needs an X display: DISPLAY, or xvfb-run (then one is started). Needs python3 and libX11 (with GTK).
set -eu
if [ $# -lt 2 ] || [ $# -gt 3 ]; then
    echo "usage: check-gui.sh <folder of kompou, kompou-gui, esbuild> <examples/hello/> [<capture.ppm>]" >&2
    exit 2
fi
bin=$(cd "$1" && pwd)
hello=$(cd "$2" && pwd)
capture=${3:-}
[ -z "$capture" ] || capture=$(cd "$(dirname "$capture")" && pwd)/$(basename "$capture")
for p in kompou kompou-gui esbuild; do
    if [ ! -x "$bin/$p" ]; then
        echo "check-gui: $bin has no $p" >&2
        exit 1
    fi
done

. /etc/os-release
echo "system: $PRETTY_NAME, $(uname -srm)"
for p in kompou kompou-gui; do
    if ldd "$bin/$p" | grep -q "not found"; then
        echo "check-gui: $p has libraries that are not found:" >&2
        ldd "$bin/$p" | grep "not found" >&2
        exit 1
    fi
done
ldd "$bin/kompou-gui" | grep -E "libwebkit2gtk|libgtk-3" || { echo "check-gui: kompou-gui does not load WebKitGTK 4.1 and GTK 3" >&2; exit 1; }
"$bin/kompou" --version

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cp -R "$hello" "$work/hello"
(cd "$work/hello" && "$bin/kompou" build installer.ts -o hello.msi)

# kompou-gui on the definition, then its window captured: run inside an X display.
cat > "$work/run.sh" <<'EOF'
set -u
# X11 even where Wayland is there too: the capture reads an X window.
GDK_BACKEND=x11 "$1/kompou-gui" "$2/installer.ts" > "$3/gui.log" 2>&1 &
pid=$!
sleep 12
if ! kill -0 $pid 2>/dev/null; then
    wait $pid; rc=$?
    echo "check-gui: kompou-gui ended (exit $rc) before its window was captured:" >&2
    cat "$3/gui.log" >&2
    exit 1
fi
python3 -I "$3/capture.py" "$4"
rc=$?
kill $pid 2>/dev/null; wait $pid 2>/dev/null
exit $rc
EOF
cat > "$work/capture.py" <<'EOF'
# Finds kompou-gui's window (the mapped window of the client whose leader window is named Kompou), reads its pixels
# with XGetImage and counts their colours; writes them as PPM when asked.
import ctypes, sys
x = ctypes.CDLL("libX11.so.6")
x.XOpenDisplay.restype = ctypes.c_void_p
x.XDefaultRootWindow.argtypes = [ctypes.c_void_p]
x.XDefaultRootWindow.restype = ctypes.c_ulong
x.XQueryTree.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.POINTER(ctypes.c_ulong), ctypes.POINTER(ctypes.c_ulong),
                         ctypes.POINTER(ctypes.POINTER(ctypes.c_ulong)), ctypes.POINTER(ctypes.c_uint)]
x.XFetchName.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.POINTER(ctypes.c_char_p)]
class Attributes(ctypes.Structure):
    _fields_ = [("x", ctypes.c_int), ("y", ctypes.c_int), ("width", ctypes.c_int), ("height", ctypes.c_int),
                ("border_width", ctypes.c_int), ("depth", ctypes.c_int), ("visual", ctypes.c_void_p),
                ("root", ctypes.c_ulong), ("class_", ctypes.c_int), ("bit_gravity", ctypes.c_int),
                ("win_gravity", ctypes.c_int), ("backing_store", ctypes.c_int), ("backing_planes", ctypes.c_ulong),
                ("backing_pixel", ctypes.c_ulong), ("save_under", ctypes.c_int), ("colormap", ctypes.c_ulong),
                ("map_installed", ctypes.c_int), ("map_state", ctypes.c_int), ("rest", ctypes.c_char * 64)]
class Image(ctypes.Structure):
    _fields_ = [("width", ctypes.c_int), ("height", ctypes.c_int), ("xoffset", ctypes.c_int), ("format", ctypes.c_int),
                ("data", ctypes.POINTER(ctypes.c_ubyte)), ("byte_order", ctypes.c_int), ("bitmap_unit", ctypes.c_int),
                ("bitmap_bit_order", ctypes.c_int), ("bitmap_pad", ctypes.c_int), ("depth", ctypes.c_int),
                ("bytes_per_line", ctypes.c_int), ("bits_per_pixel", ctypes.c_int)]
x.XGetWindowAttributes.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.POINTER(Attributes)]
x.XGetImage.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_int, ctypes.c_int, ctypes.c_uint, ctypes.c_uint,
                        ctypes.c_ulong, ctypes.c_int]
x.XGetImage.restype = ctypes.POINTER(Image)

dpy = x.XOpenDisplay(None)
if not dpy:
    sys.exit("check-gui: cannot open the display")
def windows(w):
    yield w
    r, p, ch, n = ctypes.c_ulong(), ctypes.c_ulong(), ctypes.POINTER(ctypes.c_ulong)(), ctypes.c_uint()
    if x.XQueryTree(dpy, w, ctypes.byref(r), ctypes.byref(p), ctypes.byref(ch), ctypes.byref(n)):
        for i in range(n.value):
            yield from windows(ch[i])
root = x.XDefaultRootWindow(dpy)
found = None
for leader in windows(root):
    name = ctypes.c_char_p()
    if x.XFetchName(dpy, leader, ctypes.byref(name)) and name.value == b"Kompou":
        for w in windows(root):
            a = Attributes()
            x.XGetWindowAttributes(dpy, w, ctypes.byref(a))
            if w & ~0x1FFFFF == leader & ~0x1FFFFF and a.map_state == 2 and a.width > 200 and a.height > 200:
                found = (w, a.width, a.height)
                break
    if found:
        break
if not found:
    sys.exit("check-gui: kompou-gui has no window on the display")
w, width, height = found
image = x.XGetImage(dpy, w, 0, 0, width, height, 0xFFFFFFFF, 2)  # ZPixmap
if not image or image.contents.bits_per_pixel != 32:
    sys.exit("check-gui: cannot read the window's pixels")
image = image.contents
raw = ctypes.string_at(image.data, image.bytes_per_line * height)
rgb = bytearray(width * height * 3)
for row in range(height):
    line = raw[row * image.bytes_per_line: row * image.bytes_per_line + width * 4]
    o = row * width * 3
    rgb[o:o + width * 3:3] = line[2::4]
    rgb[o + 1:o + width * 3:3] = line[1::4]
    rgb[o + 2:o + width * 3:3] = line[0::4]
colours = len(set(bytes(rgb[i:i + 3]) for i in range(0, len(rgb), 3)))
if len(sys.argv) > 1 and sys.argv[1]:
    with open(sys.argv[1], "wb") as f:
        f.write(b"P6 %d %d 255\n" % (width, height) + bytes(rgb))
print("kompou-gui: window %dx%d, %d colours" % (width, height, colours))
# The Editor with the hello definition: text, icons and the code's colours, anti-aliased (thousands of colours). A
# window WebKitGTK did not draw is one colour, or a few.
if colours < 64:
    sys.exit("check-gui: the window has %d colours: the page was not drawn" % colours)
EOF
if [ -n "${DISPLAY:-}" ]; then
    sh "$work/run.sh" "$bin" "$work/hello" "$work" "$capture"
elif command -v xvfb-run > /dev/null 2>&1; then
    xvfb-run -a -s "-screen 0 1600x1000x24" sh "$work/run.sh" "$bin" "$work/hello" "$work" "$capture"
else
    echo "check-gui: no X display (DISPLAY) and no xvfb-run" >&2
    exit 1
fi
