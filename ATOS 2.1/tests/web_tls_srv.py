import ssl, sys, http.server, threading
cert, key, port = sys.argv[1], sys.argv[2], int(sys.argv[3])
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        b = b"<html><body>Hello over TLS from ATOS test</body></html>"
        self.send_response(200); self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b)
    def log_message(self, *a): pass
s = http.server.HTTPServer(("127.0.0.1", port), H)
ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(cert, key)
if len(sys.argv) > 4 and sys.argv[4] == "tls13": ctx.minimum_version = ssl.TLSVersion.TLSv1_3
s.socket = ctx.wrap_socket(s.socket, server_side=True)
s.serve_forever()
