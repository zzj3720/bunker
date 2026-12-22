#!/bin/sh
# Disposable managed assemblies and archives, generated locally. No game files needed.
set -eu
mkdir -p out
work=$(mktemp -d out/fixtures.XXXXXXXX)
export BUNKER_FIXTURES="$(cygpath -am "$work")"
(
 cd "$work"
 csc=/c/Windows/Microsoft.NET/Framework64/v4.0.30319/csc.exe
 echo '[assembly:System.Reflection.AssemblyVersion("4.0.1.0")] public class Base {}' > base.cs
 echo 'public class Plugin:Base {}' > first.cs
 echo 'public class Addon:Plugin {}' > second.cs
 "$csc" -nologo -target:library -out:spt-core.dll base.cs
 "$csc" -nologo -target:library -out:Toolkit.dll -reference:spt-core.dll first.cs
 "$csc" -nologo -target:library -out:Addon.dll -reference:Toolkit.dll -reference:spt-core.dll second.cs
 mkdir -p pack/Wrapper/BepInEx/plugins pack/Wrapper/SPT/user/mods/UIFixes/config
 cp Toolkit.dll pack/Wrapper/BepInEx/plugins/Tyfon.UIFixes.dll
 echo '{}' > pack/Wrapper/SPT/user/mods/UIFixes/config/config.json
 echo 'test' > pack/Wrapper/SPT/user/mods/UIFixes/UIFixes.dll
 echo 'docs' > pack/Wrapper/README.md
 cd pack
 /c/Windows/System32/tar.exe -acf ../Tyfon-UIFixes-6.0.4.zip Wrapper
 /c/Windows/System32/tar.exe -acf ../Tyfon-UIFixes-6.0.4.7z Wrapper
)
if [ -z "${BUNKER_TEST_FAKE:-}" ]; then
  export BUNKER_TEST_FAKE="$BUNKER_FIXTURES/Fixture.exe"
  export BUNKER_CERT="$BUNKER_FIXTURES/test.pfx"
  /c/Windows/Microsoft.NET/Framework64/v4.0.30319/csc.exe -nologo -out:"$(cygpath -aw "$work/Fixture.exe")" "$(cygpath -aw tools/Fixture.cs)"
  (
    cd "$work"
    openssl req -x509 -newkey rsa:2048 -nodes -subj '//CN=localhost' -days 1 -keyout key.pem -out test.pem 2>/dev/null
    openssl pkcs12 -export -inkey key.pem -in test.pem -out test.pfx -passout pass:fixture
    rm key.pem
  )
fi
