use std::{env, fs, path::Path};

// Windows' firewall shows this program's name and icon when it asks.
fn main() {
    println!("cargo:rerun-if-changed=build.rs");
    println!("cargo:rerun-if-changed=src/page.html");
    if env::var("CARGO_CFG_WINDOWS").is_err() { return; }
    let here = env::var("CARGO_MANIFEST_DIR").unwrap().replace('\\', "/");
    let version = env::var("CARGO_PKG_VERSION").unwrap();
    let rc = Path::new(&env::var("OUT_DIR").unwrap()).join("link.rc");
    fs::write(&rc, format!(r#"1 ICON "{here}/../explorer/app.ico"
1 VERSIONINFO
FILEVERSION {numbers},0
PRODUCTVERSION {numbers},0
BEGIN
  BLOCK "StringFileInfo"
  BEGIN
    BLOCK "040904B0"
    BEGIN
      VALUE "FileDescription", "WuYou WorkDesk - phone link"
      VALUE "ProductName", "WuYou"
      VALUE "FileVersion", "{version}"
      VALUE "ProductVersion", "{version}"
      VALUE "OriginalFilename", "WuYouLink.exe"
    END
  END
  BLOCK "VarFileInfo"
  BEGIN
    VALUE "Translation", 0x0409, 1200
  END
END
"#, numbers = version.replace('.', ","))).unwrap();
    embed_resource::compile(&rc, embed_resource::NONE).manifest_optional().unwrap();
}
