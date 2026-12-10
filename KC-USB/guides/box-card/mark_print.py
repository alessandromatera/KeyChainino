"""Writes kc-mark-print.svg: the KeyChainino mark for a black-only laser print, made from the site's
colour mark (web/design/logo/kc-mark-colour.svg). White board, black outline, the lit LEDs black,
the unlit ones left out (a laser turns light grey into dots), the buttons outlined."""
import os
here = os.path.dirname(os.path.abspath(__file__))
s = open(os.path.join(here, "../../web/design/logo/kc-mark-colour.svg")).read()
for a, b in [
    ('fill="#f8f8f5" fill-rule="evenodd" stroke="#e6dfd5" stroke-width="0.163"',
     'fill="#ffffff" fill-rule="evenodd" stroke="#000000" stroke-width="0.2"'),
    ('fill="#ff2e20"', 'fill="#000000"'),
    ('fill="#e3e0d8"', 'fill="none"'),
    ('fill="#9a8a82"', 'fill="#ffffff" stroke="#000000" stroke-width="0.14"'),
    ('fill="#3b3532"', 'fill="#000000"'),
    (' width="28" height="52" aria-hidden="true" focusable="false"', ''),
]:
    assert s.count(a) == 1, a
    s = s.replace(a, b)
s = s.replace('viewBox="-0.081 -0.081 4.563 8.463"', 'viewBox="-0.1 -0.1 4.6 8.5"')
open(os.path.join(here, "kc-mark-print.svg"), "w").write(s)
print("kc-mark-print.svg written")
