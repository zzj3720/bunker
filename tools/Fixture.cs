// Windows test double. Compiled only by fixtures.sh, never packaged with Bunker.
using System;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Net.Security;
using System.Text;
using System.Text.RegularExpressions;
using System.Security.Cryptography.X509Certificates;
using System.IO.Compression;

class Fixture {
  static void Main(string[] args) {
    if (AppDomain.CurrentDomain.FriendlyName.ToLowerInvariant().Contains("escapefromtarkov")) {
      File.WriteAllText("game_args.txt", string.Join(" ", args));
      return;
    }
    Console.CancelKeyPress += delegate {
      Console.WriteLine("Saving profiles");
      Environment.Exit(0);
    };
    var cert = new X509Certificate2(Environment.GetEnvironmentVariable("BUNKER_CERT"), "fixture",
                                    X509KeyStorageFlags.DefaultKeySet);
    var config = File.ReadAllText("SPT_Data/configs/http.json");
    int port = int.Parse(Regex.Match(config, @"\d+").Value);
    var server = new TcpListener(IPAddress.Loopback, port);
    Console.WriteLine("[WARN] fixture warning");
    Console.Error.WriteLine("[ERROR] fixture error");
    server.Start();
    for (;;) {
      using (var client = server.AcceptTcpClient()) using (var stream = new SslStream(client.GetStream())) {
        try {
          stream.AuthenticateAsServer(cert, false, System.Security.Authentication.SslProtocols.Tls12,
                                      false);
          var headers = "";
          while (!headers.EndsWith("\r\n\r\n")) {
            int b = stream.ReadByte();
            if (b < 0 || headers.Length > 16384)
              throw new IOException();
            headers += (char)b;
          }
          var length = Regex.Match(headers, @"(?i)Content-Length: (\d+)");
          var request = "";
          if (length.Success && int.Parse(length.Groups[1].Value) > 6) {
            var data = new BinaryReader(stream).ReadBytes(int.Parse(length.Groups[1].Value));
            using (var deflate = new DeflateStream(new MemoryStream(data, 2, data.Length - 6),
                                                   CompressionMode.Decompress)) request =
                new StreamReader(deflate).ReadToEnd();
          }
          var token = "6afeab5dc8ca1f0ed4b321be";
          var body = headers.Contains("/profiles ")
                         ? "[{\"username\":\"bear\",\"currlvl\":34,\"profileId\":\"" + token + "\"}]"
                     : headers.Contains("/server/connect ")
                         ? "{\"editions\":[\"Standard\",\"Edge Of Darkness\"]}"
                     : request.Contains("\"bear\"") ? token
                                                    : "FAILED";
          var reply = Encoding.ASCII.GetBytes(
              "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " + body.Length + "\r\n\r\n" + body);
          stream.Write(reply, 0, reply.Length);
        } catch (IOException) {
        } catch (System.Security.Authentication.AuthenticationException) {
        }
      }
    }
  }
}
