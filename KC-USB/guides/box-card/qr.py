"""Writes qr.svg: the box card's QR code to the owner's guide.
Needs the `qrcode` package (pip install qrcode); run once when the address changes."""
import os, qrcode
URL = "https://keychainino.com/docs/kc-usb/owners-guide/"
q = qrcode.QRCode(error_correction=qrcode.constants.ERROR_CORRECT_M, border=0)
q.add_data(URL); q.make(fit=True)
m = q.get_matrix(); n = len(m)
path = "".join(f"M{x} {y}h1v1h-1z" for y, row in enumerate(m) for x, v in enumerate(row) if v)
svg = (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {n} {n}" shape-rendering="crispEdges">'
       f'<!-- {URL} --><path fill="#000" d="{path}"/></svg>\n')
open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "qr.svg"), "w").write(svg)
print(f"qr.svg: version {q.version}, {n} modules, {URL}")
