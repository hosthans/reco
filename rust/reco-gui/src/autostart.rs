//! Starts the window with `--background` when the user signs in. The entry is the setting.

use std::{
    io,
    path::{Path, PathBuf},
    process::Command,
};

const RUN_KEY: &str = r"HKCU\Software\Microsoft\Windows\CurrentVersion\Run";

fn entry_file() -> PathBuf {
    let home = PathBuf::from(std::env::var_os("HOME").unwrap_or_else(|| "/tmp".into()));
    if cfg!(target_os = "macos") {
        home.join("Library/LaunchAgents/org.reco.app.autostart.plist")
    } else {
        home.join(".config/autostart/reco.desktop")
    }
}

fn xml(text: &str) -> String {
    text.replace('&', "&amp;")
        .replace('<', "&lt;")
        .replace('>', "&gt;")
}

/// Starting the app bundle lets macOS know that it runs, so that it is not started twice.
fn launch_agent(program: &Path) -> String {
    let bundle = program
        .ancestors()
        .find(|path| path.extension().is_some_and(|end| end == "app"));
    let words = match bundle {
        Some(bundle) => vec![
            "/usr/bin/open".to_string(),
            // A new instance, so that --background arrives also if macOS has reopened reco.
            "-n".into(),
            "-g".into(),
            "-a".into(),
            bundle.display().to_string(),
            "--args".into(),
            "--background".into(),
        ],
        None => vec![program.display().to_string(), "--background".into()],
    };
    let words: String = words
        .iter()
        .map(|word| format!("<string>{}</string>", xml(word)))
        .collect();
    format!(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>\
         <key>Label</key><string>org.reco.app.autostart</string>\
         <key>ProgramArguments</key><array>{words}</array>\
         <key>RunAtLoad</key><true/></dict></plist>\n"
    )
}

fn desktop_entry(program: &Path) -> String {
    let mut path = String::new();
    for letter in program.display().to_string().chars() {
        if matches!(letter, '"' | '\\' | '$' | '`') {
            path.push('\\');
        }
        path.push(letter);
    }
    format!("[Desktop Entry]\nType=Application\nName=reco\nExec=\"{path}\" --background\n")
}

fn registry(words: &[&str]) -> io::Result<()> {
    let mut command = Command::new("reg");
    #[cfg(windows)]
    std::os::windows::process::CommandExt::creation_flags(&mut command, 0x0800_0000);
    let output = command.args(words).output()?;
    if output.status.success() {
        Ok(())
    } else {
        Err(io::Error::other("the registry entry could not be changed"))
    }
}

pub fn is_on() -> bool {
    if cfg!(windows) {
        registry(&["query", RUN_KEY, "/v", "reco"]).is_ok()
    } else {
        entry_file().is_file()
    }
}

pub fn set(on: bool) -> io::Result<()> {
    let program = std::env::current_exe()?;
    if cfg!(windows) {
        let value = format!("\"{}\" --background", program.display());
        return if on {
            registry(&[
                "add", RUN_KEY, "/v", "reco", "/t", "REG_SZ", "/d", &value, "/f",
            ])
        } else {
            registry(&["delete", RUN_KEY, "/v", "reco", "/f"])
        };
    }
    let file = entry_file();
    if !on {
        return std::fs::remove_file(file);
    }
    if let Some(folder) = file.parent() {
        std::fs::create_dir_all(folder)?;
    }
    let entry = if cfg!(target_os = "macos") {
        launch_agent(&program)
    } else {
        desktop_entry(&program)
    };
    std::fs::write(file, entry)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn entries_start_in_the_background() {
        let agent = launch_agent(Path::new("/Applications/reco.app/Contents/MacOS/reco-gui"));
        assert!(agent.contains("<string>/Applications/reco.app</string>"));
        assert!(agent.contains("<string>--background</string>"));
        assert!(launch_agent(Path::new("/a&b/reco-gui")).contains("/a&amp;b/reco-gui"));
        let entry = desktop_entry(Path::new("/opt/my $reco/reco-gui"));
        assert!(entry.contains("Exec=\"/opt/my \\$reco/reco-gui\" --background\n"));
    }
}
