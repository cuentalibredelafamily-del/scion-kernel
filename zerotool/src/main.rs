//! zerotool: one debug entry point for the Galaxy S6 (zeroflte) iOS port.
//!
//! It wraps the existing CLIs instead of reimplementing them:
//!   - op10tool  (akshaynexus/iOSPlus10): native USB boot. `op10tool bootlog` reads the
//!     kernel's 0367 boot log slots over the USB Ethernet gadget (UDP 5141); `op10tool ctl`
//!     sends commands to the kernel's UDP 5141 server. The live console is the kernel's
//!     negroni USB gadget streaming UDP 5140 (this tool listens on it).
//!   - oneios-tool (akshaynexus/OneiOS): hosted boot under Android, over adb
//!     (`phone log --follow`, `phone stage`, `phone image-check`, ...).
//!
//! Hosted boot detection: adb shows Android with /data/local/tmp/oneios (OneiOS stage).
//! Otherwise the boot is native (TWRP image on the S6).

use clap::{Parser, Subcommand, ValueEnum};
use std::env;
use std::fs::{self, OpenOptions};
use std::io::{self, Write};
use std::net::UdpSocket;
use std::path::{Path, PathBuf};
use std::process::{exit, Command, Stdio};
use std::time::{Duration, SystemTime, UNIX_EPOCH};

const DEFAULT_HOST: &str = "192.168.7.2";
const USB_LIVE_LOG_PORT: u16 = 5140;

#[derive(Parser)]
#[command(
    name = "zerotool",
    version,
    about = "Galaxy S6 (zeroflte) port debug CLI: wraps op10tool (native USB boot) and oneios-tool (hosted adb boot)."
)]
struct Cli {
    /// How the phone boots. auto: hosted when adb shows the OneiOS stage, else native.
    #[arg(long, global = true, value_enum, default_value_t = Mode::Auto)]
    mode: Mode,
    /// adb device serial (passed to adb -s and ANDROID_SERIAL).
    #[arg(long, global = true)]
    serial: Option<String>,
    #[command(subcommand)]
    cmd: Cmd,
}

#[derive(Clone, Copy, ValueEnum, PartialEq, Eq)]
enum Mode {
    Auto,
    Native,
    Hosted,
}

#[derive(Subcommand)]
enum Cmd {
    /// Capture and decode the boot log.
    /// native: op10tool bootlog (0367 slots, UDP 5141 or --file);
    /// hosted: oneios-tool phone log --file xnuhost --save.
    BootLog {
        /// native: only the newest COUNT boots (1..=8).
        #[arg(long)]
        count: Option<usize>,
        /// native: the phone's USB Ethernet address.
        #[arg(long, default_value = DEFAULT_HOST)]
        host: String,
        /// directory for bootlog-<boot>.txt / hosted logs.
        #[arg(long, default_value = "logs")]
        out: PathBuf,
        /// native: read an area dump instead of the phone.
        #[arg(long)]
        file: Option<PathBuf>,
        /// native: kernel builds directory for LC_UUID name lookup.
        #[arg(long)]
        kernels: Option<PathBuf>,
        /// hosted: only the last N lines of the log.
        #[arg(long)]
        tail: Option<usize>,
    },
    /// Fetch the last panic and print its lines.
    /// native: newest 0367 boot log slot (panic text, backtraces, end mark);
    /// hosted: xnuhost.log tail over adb, filtered for panic lines.
    Panic {
        #[arg(long, default_value = DEFAULT_HOST)]
        host: String,
        #[arg(long, default_value = "logs")]
        out: PathBuf,
        /// native: read an area dump instead of the phone.
        #[arg(long)]
        file: Option<PathBuf>,
    },
    /// Live console.
    /// native: UDP 5140 from the negroni USB Ethernet gadget (CDC-ECM 1209:0001);
    /// hosted: adb oneios-tool phone log [--follow] (xnuhost.log, or --file ioslog).
    Log {
        /// keep following (hosted: tail -f style; native: listen until Ctrl-C).
        #[arg(long)]
        follow: bool,
        /// hosted: log name (xnuhost, ioslog, switch, ...).
        #[arg(long)]
        file: Option<String>,
        /// hosted: last N lines.
        #[arg(long)]
        tail: Option<usize>,
        /// save to this file (native default: logs/usblog-<date>.txt).
        #[arg(long)]
        save: Option<PathBuf>,
        /// native: UDP port of the live console stream.
        #[arg(long, default_value_t = USB_LIVE_LOG_PORT)]
        port: u16,
        /// native: bind address for the UDP listener.
        #[arg(long, default_value = "0.0.0.0")]
        bind: String,
    },
    /// Command server over USB UDP 5141 (native only; op10tool ctl).
    Ctl {
        #[arg(trailing_var_arg = true, allow_hyphen_values = true)]
        args: Vec<String>,
    },
    /// Stage and check images over adb.
    /// hosted: oneios-tool phone (stage, status, sums, image-check, ...);
    /// native/TWRP: adb passthrough (status shows adb devices + getprop).
    Phone {
        #[arg(trailing_var_arg = true, allow_hyphen_values = true)]
        args: Vec<String>,
    },
}

fn main() {
    let cli = Cli::parse();
    let mode = cli.mode;
    let serial = cli.serial.clone();
    let serial = serial.as_deref();
    let code = match cli.cmd {
        Cmd::BootLog { count, host, out, file, kernels, tail } => {
            boot_log(mode, serial, count, &host, &out, file, kernels, tail)
        }
        Cmd::Panic { host, out, file } => panic_log(mode, serial, &host, &out, file),
        Cmd::Log { follow, file, tail, save, port, bind } => {
            log_cmd(mode, serial, follow, file, tail, save, port, &bind)
        }
        Cmd::Ctl { args } => ctl_cmd(mode, serial, &args),
        Cmd::Phone { args } => phone_cmd(mode, serial, &args),
    };
    exit(code);
}

fn hosted_mode(mode: Mode, serial: Option<&str>) -> bool {
    match mode {
        Mode::Native => false,
        Mode::Hosted => true,
        Mode::Auto => adb_probe_hosted(serial),
    }
}

fn adb_command(serial: Option<&str>) -> Command {
    let program = env::var("ZEROTOOL_ADB").unwrap_or_else(|_| "adb".to_string());
    let mut c = Command::new(program);
    if let Some(s) = serial {
        c.arg("-s").arg(s);
    }
    c
}

fn adb_probe_hosted(serial: Option<&str>) -> bool {
    match adb_command(serial)
        .arg("shell")
        .arg("test -d /data/local/tmp/oneios && echo oneios || echo none")
        .stderr(Stdio::null())
        .output()
    {
        Ok(o) => String::from_utf8_lossy(&o.stdout).contains("oneios"),
        Err(_) => false,
    }
}

fn install_hint_err(bin: &str, install_hint: &str) -> i32 {
    eprintln!("error: `{bin}` is not on PATH.");
    eprintln!("install it with: {install_hint}");
    127
}

fn op10tool(args: &[String]) -> i32 {
    let bin = env::var("ZEROTOOL_OP10TOOL").unwrap_or_else(|_| "op10tool".to_string());
    match Command::new(&bin).args(args).status() {
        Ok(st) => st.code().unwrap_or(1),
        Err(e) if e.kind() == io::ErrorKind::NotFound => install_hint_err(
            &bin,
            "cargo install --git https://github.com/akshaynexus/iOSPlus10 op10tool",
        ),
        Err(e) => {
            eprintln!("error: cannot run {bin}: {e}");
            1
        }
    }
}

fn oneios_tool(args: &[String], serial: Option<&str>) -> i32 {
    let bin = env::var("ZEROTOOL_ONEIOS_TOOL").unwrap_or_else(|_| "oneios-tool".to_string());
    let mut c = Command::new(&bin);
    c.args(args);
    if let Some(s) = serial {
        c.env("ANDROID_SERIAL", s);
    }
    match c.status() {
        Ok(st) => st.code().unwrap_or(1),
        Err(e) if e.kind() == io::ErrorKind::NotFound => install_hint_err(
            &bin,
            "cargo install --git https://github.com/akshaynexus/OneiOS oneios-tool",
        ),
        Err(e) => {
            eprintln!("error: cannot run {bin}: {e}");
            1
        }
    }
}

fn stamp() -> u64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_secs())
        .unwrap_or(0)
}

fn ensure_dir(p: &Path) -> bool {
    if let Err(e) = fs::create_dir_all(p) {
        eprintln!("error: cannot create {}: {e}", p.display());
        return false;
    }
    true
}

fn boot_log(
    mode: Mode,
    serial: Option<&str>,
    count: Option<usize>,
    host: &str,
    out: &Path,
    file: Option<PathBuf>,
    kernels: Option<PathBuf>,
    tail: Option<usize>,
) -> i32 {
    if hosted_mode(mode, serial) {
        if !ensure_dir(out) {
            return 1;
        }
        let path = out.join(format!("bootlog-hosted-{}.log", stamp()));
        let mut args: Vec<String> = vec![
            "phone".into(),
            "log".into(),
            "--file".into(),
            "xnuhost".into(),
            "--save".into(),
            path.display().to_string(),
        ];
        if let Some(n) = tail {
            args.push("--tail".into());
            args.push(n.to_string());
        }
        println!("hosted boot: {}", path.display());
        return oneios_tool(&args, serial);
    }
    let mut args: Vec<String> = vec!["bootlog".into()];
    if let Some(n) = count {
        args.push(n.to_string());
    }
    args.push("--host".into());
    args.push(host.into());
    args.push("--out".into());
    args.push(out.display().to_string());
    if let Some(f) = file {
        args.push("--file".into());
        args.push(f.display().to_string());
    }
    if let Some(k) = kernels {
        args.push("--kernels".into());
        args.push(k.display().to_string());
    }
    op10tool(&args)
}

fn panic_log(
    mode: Mode,
    serial: Option<&str>,
    host: &str,
    out: &Path,
    file: Option<PathBuf>,
) -> i32 {
    if hosted_mode(mode, serial) {
        if !ensure_dir(out) {
            return 1;
        }
        let path = out.join(format!("panic-hosted-{}.log", stamp()));
        let args: Vec<String> = vec![
            "phone".into(),
            "log".into(),
            "--file".into(),
            "xnuhost".into(),
            "--tail".into(),
            "3000".into(),
            "--save".into(),
            path.display().to_string(),
        ];
        let code = oneios_tool(&args, serial);
        if code == 0 {
            print_panic_lines(&path);
            println!(
                "saved: {}\nnext: symbolize the addresses with `oneios-tool sym kernel` (see oneios-tool README).",
                path.display()
            );
        }
        return code;
    }
    // Native: the 0367 boot log keeps the panic log (registers, backtrace) in the
    // newest slot; op10tool bootlog 1 prints the end mark and the last 5 lines.
    let mut args: Vec<String> = vec![
        "bootlog".into(),
        "1".into(),
        "--host".into(),
        host.into(),
        "--out".into(),
        out.display().to_string(),
    ];
    if let Some(f) = file {
        args.push("--file".into());
        args.push(f.display().to_string());
    }
    let code = op10tool(&args);
    if code == 0 {
        if let Some(newest) = newest_bootlog(out) {
            println!("newest boot log: {}", newest.display());
            print_panic_lines(&newest);
        }
    }
    code
}

fn newest_bootlog(out: &Path) -> Option<PathBuf> {
    let mut best: Option<(SystemTime, PathBuf)> = None;
    for e in fs::read_dir(out).ok()?.flatten() {
        let p = e.path();
        let name = p.file_name()?.to_string_lossy().to_string();
        if name.starts_with("bootlog-") && name.ends_with(".txt") {
            let t = e.metadata().and_then(|m| m.modified()).unwrap_or(UNIX_EPOCH);
            if best.as_ref().map_or(true, |(bt, _)| t > *bt) {
                best = Some((t, p));
            }
        }
    }
    best.map(|(_, p)| p)
}

fn print_panic_lines(path: &Path) {
    let text = match fs::read_to_string(path) {
        Ok(t) => t,
        Err(e) => {
            eprintln!("warning: cannot read {}: {e}", path.display());
            return;
        }
    };
    let needles = ["panic", "kernel trap", "backtrace", "fault", "trap"];
    let hits: Vec<&str> = text
        .lines()
        .filter(|l| {
            let low = l.to_lowercase();
            needles.iter().any(|n| low.contains(n))
        })
        .collect();
    if hits.is_empty() {
        println!("no panic lines found in {}", path.display());
    } else {
        println!("--- panic lines ({}) ---", path.display());
        for l in hits.iter().take(200) {
            println!("{l}");
        }
    }
}

fn log_cmd(
    mode: Mode,
    serial: Option<&str>,
    follow: bool,
    file: Option<String>,
    tail: Option<usize>,
    save: Option<PathBuf>,
    port: u16,
    bind: &str,
) -> i32 {
    if hosted_mode(mode, serial) {
        let mut args: Vec<String> = vec!["phone".into(), "log".into()];
        if let Some(f) = file {
            args.push("--file".into());
            args.push(f);
        }
        if let Some(t) = tail {
            args.push("--tail".into());
            args.push(t.to_string());
        }
        if follow {
            args.push("--follow".into());
        }
        if let Some(s) = save {
            args.push("--save".into());
            args.push(s.display().to_string());
        }
        return oneios_tool(&args, serial);
    }
    if follow {
        let out = save.unwrap_or_else(|| PathBuf::from("logs").join(format!("usblog-{}.txt", stamp())));
        if let Some(parent) = out.parent() {
            if !parent.as_os_str().is_empty() && !ensure_dir(parent) {
                return 1;
            }
        }
        let sock = match UdpSocket::bind(format!("{bind}:{port}")) {
            Ok(s) => s,
            Err(e) => {
                eprintln!("error: cannot bind UDP {bind}:{port}: {e}");
                return 1;
            }
        };
        let mut f = match OpenOptions::new().create(true).append(true).open(&out) {
            Ok(f) => f,
            Err(e) => {
                eprintln!("error: cannot open {}: {e}", out.display());
                return 1;
            }
        };
        eprintln!(
            "listening for the negroni USB live log on UDP {bind}:{port}; Ctrl-C to stop; saving to {}",
            out.display()
        );
        let mut buf = [0u8; 65535];
        loop {
            match sock.recv_from(&mut buf) {
                Ok((n, _from)) => {
                    let text = String::from_utf8_lossy(&buf[..n]);
                    print!("{text}");
                    let _ = io::stdout().flush();
                    let _ = f.write_all(text.as_bytes());
                    let _ = f.flush();
                }
                Err(e) => {
                    eprintln!("warning: UDP receive failed: {e}");
                    std::thread::sleep(Duration::from_millis(200));
                }
            }
        }
    }
    // Native, not following: try the pstore record over adb (read in TWRP after a run).
    let out = adb_command(serial)
        .args([
            "shell",
            "cat /sys/fs/pstore/pmsg-ramoops-0 2>/dev/null || su -c 'cat /sys/fs/pstore/pmsg-ramoops-0' 2>/dev/null",
        ])
        .output();
    match out {
        Ok(o) if !o.stdout.is_empty() => {
            print!("{}", String::from_utf8_lossy(&o.stdout));
            if let Some(s) = save {
                let _ = fs::write(&s, &o.stdout);
            }
            0
        }
        _ => {
            eprintln!(
                "error: no live console source. For a running native image use `zerotool log --follow` (UDP {port}),\n       for the last boots use `zerotool boot-log`, or boot TWRP and read pstore."
            );
            1
        }
    }
}

fn ctl_cmd(mode: Mode, serial: Option<&str>, args: &[String]) -> i32 {
    if hosted_mode(mode, serial) {
        eprintln!("error: ctl (UDP 5141) is the native kernel command server and has no hosted equivalent.");
        eprintln!("       hosted boot: use `zerotool log --follow` or `zerotool phone log ...`.");
        return 2;
    }
    if args.is_empty() {
        let a: Vec<String> = vec!["ctl".into(), "--help".into()];
        return op10tool(&a);
    }
    let mut a: Vec<String> = vec!["ctl".into()];
    a.extend(args.iter().cloned());
    op10tool(&a)
}

fn phone_cmd(mode: Mode, serial: Option<&str>, args: &[String]) -> i32 {
    if hosted_mode(mode, serial) {
        if args.first().map(String::as_str) == Some("adb") {
            return adb_passthrough(serial, &args[1..]);
        }
        let mut a: Vec<String> = vec!["phone".into()];
        a.extend(args.iter().cloned());
        return oneios_tool(&a, serial);
    }
    // Native/TWRP: adb passthrough; `status` also prints the device properties.
    if args.is_empty() || args.first().map(String::as_str) == Some("status") {
        let devices = adb_command(None).arg("devices").arg("-l").status();
        if devices.is_err() {
            eprintln!("error: `adb` is not on PATH (set ZEROTOOL_ADB to the adb.exe path).");
            return 127;
        }
        let _ = adb_command(serial)
            .args([
                "shell",
                "for p in ro.product.manufacturer ro.product.model ro.product.device ro.soc.model; do echo \"$p=$(getprop $p)\"; done",
            ])
            .status();
        return 0;
    }
    adb_passthrough(serial, args)
}

fn adb_passthrough(serial: Option<&str>, args: &[String]) -> i32 {
    match adb_command(serial).args(args).status() {
        Ok(st) => st.code().unwrap_or(1),
        Err(e) if e.kind() == io::ErrorKind::NotFound => {
            eprintln!("error: `adb` is not on PATH (set ZEROTOOL_ADB to the adb.exe path).");
            127
        }
        Err(e) => {
            eprintln!("error: cannot run adb: {e}");
            1
        }
    }
}
