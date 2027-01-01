#!/usr/bin/env python3
"""The proxy's page simplifier: a sample page (no network)."""
import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
from atos_web_simplify import simplify

P = '''<!doctype html><html><head><title>T &amp; x</title><style>a{}</style></head><body class="has-cookie-bar">
<script>var a="<p>zle</p>"</script><div class="cookie-banner">ciasteczka</div><div class="adslot">reklama1</div>
<div style="display: none">ukryte</div><div class="header-load"><h1>Naglowek</h1></div>
<ul><li><a href="/art/1"><img data-src="//img.pl/a.webp" width="1200" height="600" src="data:xx">Tytul</a>
<li><a href="#x">kotwica</a><li><a href="/pusty"><span></span></a></ul><img src="p.gif" width="1" height="1">
<table><tr><td colspan="2">komorka<td></table><form><input>szukaj</form>''' + "<p>tekst artykulu</p>" * 20
s = simplify(P, "https://www.onet.pl/x?q=1")[0].decode()
for bad in ("zle", "ciasteczka", "reklama1", "ukryte", "szukaj", "/pusty", "p.gif"):
    assert bad not in s, bad
for good in ("Naglowek", "https://www.onet.pl/art/1", "https://img.pl/a.webp", 'width="700" height="350"',
             "Tytul", "kotwica", 'colspan="2"', "atos_raw=1"):
    assert good in s, good
assert len(simplify("<p>x</p>" * 100000, "http://a/")[0]) < 150 * 1024
assert b"JavaScripcie" in simplify("<div id=root></div>", "http://a/")[0]
M = "<body><ul>" + "".join('<li><a href="/k%d">Dzial %d</a></li>' % (i, i) for i in range(8)) + "</ul></body>"
m = simplify(M, "http://a/")[0].decode()
assert "<li>" not in m and m.count(" | ") == 7 and "http://a/k3" in m
F = lambda u: "<rss><item><title><![CDATA[Nowina]]></title><link>/n1</link><description>&lt;img src=x&gt; Opis</description></item></rss>"
f = simplify("<div></div>", "https://www.onet.pl/", F)[0].decode()
assert "Nowina" in f and "Opis" in f and "https://wiadomosci.onet.pl/n1" in f and "<img" not in f
assert "Nowina" not in simplify("<div></div>", "https://www.onet.pl/artykul", F)[0].decode()
long_ = simplify("<p>x</p>" * 100000, "http://a/")[0]
assert long_.count(b"</p>") == long_.count(b"<p>")
print("web_simplify_test: PASS")
