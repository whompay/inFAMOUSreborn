//! NVIDIA's DLSS and AMD's FSR kits. They are not part of the port: the launcher shows their license, and only
//! after the player accepted it gets the files the build needs from NVIDIA's / AMD's own GitHub repositories.
//! CMake finds them in `dlss-sdk` and `fsr-sdk` (ps3recomp/CMakeLists.txt), so the next build has the options.

use std::path::{Path, PathBuf};
use std::process::Stdio;

use crate::{update, util};

/// Path in the repository and in the kit's folder, bytes, git blob id.
type KitFile = (&'static str, u64, &'static str);

pub struct Kit {
    /// "NVIDIA DLSS"
    pub name: &'static str,
    pub owner: &'static str,
    pub version: &'static str,
    /// What the player gets.
    pub gives: &'static str,
    /// Which graphics card it needs.
    pub needs: &'static str,
    /// Part of the graphics card's name if only some can use it.
    pub card: Option<&'static str>,
    /// The main points of the license, in our words.
    pub terms: &'static str,
    pub repo: &'static str,
    commit: &'static str,
    folder: &'static str,
    /// The first file is the license.
    files: &'static [KitFile],
}

pub static DLSS: Kit = Kit {
    name: "NVIDIA DLSS",
    owner: "NVIDIA",
    version: "310.9.16",
    gives: "DLAA and DLSS Quality, Balanced and Performance",
    needs: "Needs an NVIDIA RTX graphics card.",
    card: Some("RTX"),
    terms: "NVIDIA asks that you are of legal age, or that a parent or guardian agrees for you. You may not pass the files on by themselves or take them apart.",
    repo: "NVIDIA/DLSS",
    commit: "9981c6350dc58c0ce21f024fd65e31e851c31689",
    folder: "dlss-sdk",
    files: DLSS_FILES,
};

pub static FSR: Kit = Kit {
    name: "AMD FSR",
    owner: "AMD",
    version: "SDK 2.4.0",
    gives: "FSR Native AA, Quality, Balanced and Performance",
    needs: "Works on graphics cards from NVIDIA, AMD and Intel. FSR 4 needs a Radeon RX 9000; others get FSR 3.1.",
    card: None,
    terms: "AMD gives no warranty for the files, and you may not take them apart.",
    repo: "GPUOpen-LibrariesAndSDKs/FidelityFX-SDK",
    commit: "7539ae8b6568ad29ed78a753404351daf3b5cca7",
    folder: "fsr-sdk",
    files: FSR_FILES,
};

const DLSS_FILES: &[KitFile] = &[
    (
        "LICENSE.txt",
        26620,
        "80756566d773cdac55179c5ae16c4495df7f73b5",
    ),
    (
        "include/nvsdk_ngx.h",
        40289,
        "ae6b49174049eed69cc377b2fffd3c901651f764",
    ),
    (
        "include/nvsdk_ngx_defs.h",
        44313,
        "807fa2475e90214f6846b9b4840be92e7bd66b5b",
    ),
    (
        "include/nvsdk_ngx_helpers_d3d.h",
        31976,
        "664f99d95d3f8375304dc558ec601a66635ade7b",
    ),
    (
        "include/nvsdk_ngx_loader.h",
        13252,
        "13756a449673327b08dfc9e6715937636de4ca48",
    ),
    (
        "include/nvsdk_ngx_params.h",
        7744,
        "014d9f4adec600ea3677947b7f98258da9f9c7fc",
    ),
    (
        "include/nvsdk_ngx_standalone_common.h",
        12985,
        "e765305ff16f92714269410a76c2bac3ffdb76f8",
    ),
    (
        "include/nvsdk_ngx_standalone_cuda.h",
        10906,
        "98c248bbac9ec263564ae5fe7735db4a6afac1c5",
    ),
    (
        "lib/Windows_x86_64/x64/nvsdk_ngx_d.lib",
        4090658,
        "0ce76bb837102e2c695e89eb1a3d3317811feadf",
    ),
    (
        "lib/Windows_x86_64/rel/nvngx_dlss.dll",
        58956912,
        "23c4672e4a31ef303e8f98ff4f0d146bd1718ccf",
    ),
];
const FSR_FILES: &[KitFile] = &[
    (
        "docs/license.md",
        65681,
        "abfeaf46c5aaea767cef4379d2890735dcc66207",
    ),
    (
        "Kits/FidelityFX/api/include/dx12/ffx_api_dx12.h",
        11323,
        "1b711807c597630f4a8d2dfa2572a845c069829a",
    ),
    (
        "Kits/FidelityFX/api/include/ffx_api.h",
        10848,
        "d351c168edad86d0f7851bfd8ff5eb77be3667f0",
    ),
    (
        "Kits/FidelityFX/api/include/ffx_api_loader.h",
        2977,
        "ac05ec4bbd5d338643825d81c0ffccd5fbbd1c3e",
    ),
    (
        "Kits/FidelityFX/api/include/ffx_api_matrix_helpers.h",
        3343,
        "bb8a48231b03571d62c6b4d79381577f1c612cd1",
    ),
    (
        "Kits/FidelityFX/api/include/ffx_api_types.h",
        13637,
        "380c4c0a1bcc7eb9bb4097f1046de886f9f4c587",
    ),
    (
        "Kits/FidelityFX/upscalers/include/ffx_upscale.h",
        19576,
        "9d4a3e5f6c60cf601c42bfb9953c6e1a1a481891",
    ),
    (
        "Kits/FidelityFX/signedbin/amd_fidelityfx_loader_dx12.dll",
        39184,
        "f1afee09dd3bcded005c722b1e94befb3ee3f9e6",
    ),
    (
        "Kits/FidelityFX/signedbin/amd_fidelityfx_upscaler_dx12.dll",
        57664272,
        "6d01d9f52c412fc336350f04e948eb1bee196a38",
    ),
];

impl Kit {
    pub fn bytes(&self) -> u64 {
        self.files.iter().map(|f| f.1).sum()
    }

    /// The page the files come from.
    pub fn page(&self) -> String {
        format!("https://github.com/{}/tree/{}", self.repo, self.commit)
    }

    /// The license on NVIDIA's / AMD's page.
    pub fn license_page(&self) -> String {
        format!(
            "https://github.com/{}/blob/{}/{}",
            self.repo, self.commit, self.files[0].0
        )
    }

    fn url(&self, path: &str) -> String {
        format!(
            "{}/{}/{}/{}",
            update::raw_base(),
            self.repo,
            self.commit,
            update::url_path(path)
        )
    }

    /// The license text itself, checked like every other file, for the question before the download.
    pub fn license(&self) -> Result<String, String> {
        let (path, _, sha) = self.files[0];
        let url = self.url(path);
        let out = update::curl_cmd(&update::public_remote(self.repo), &url, None, false)
            .stdout(Stdio::piped())
            .stderr(Stdio::piped())
            .output()
            .map_err(|e| format!("could not run curl (it is part of Windows 10 and 11): {e}"))?;
        if !out.status.success() {
            return Err(format!(
                "The license could not be loaded from {}'s page on GitHub. Check your internet connection and try again.\n\n({})",
                self.owner,
                String::from_utf8_lossy(&out.stderr).trim()
            ));
        }
        if update::blob_sha(&out.stdout) != sha {
            return Err(format!("{} arrived damaged; try again", path));
        }
        Ok(String::from_utf8_lossy(&out.stdout).replace('\r', ""))
    }

    /// Get what is missing into `root`. Every file is checked before the kit's folder is touched, so a stopped or
    /// damaged download never leaves half a kit there.
    pub fn download(
        &self,
        root: &Path,
        progress: &dyn Fn(u64, u64, &str),
        stopped: &dyn Fn() -> bool,
    ) -> Result<(), String> {
        let dest = root.join(self.folder);
        let work = root.join(".installer").join("kits").join(self.folder);
        let missing: Vec<&KitFile> = self
            .files
            .iter()
            .filter(|f| !update::local_matches(&util::join_slash(&dest, f.0), f.2))
            .collect();
        let total: u64 = missing.iter().map(|f| f.1).sum();
        if let Some(free) = util::free_space(root) {
            if free < total * 2 + (64 << 20) {
                return Err(format!(
                    "not enough free space on this drive for {} ({} needed)",
                    self.name,
                    util::human_bytes(total * 2 + (64 << 20))
                ));
            }
        }
        let mut done = 0u64;
        let mut ready: Vec<(PathBuf, PathBuf)> = Vec::new();
        for &&(path, size, sha) in &missing {
            let tmp = util::join_slash(&work, path);
            // A download that was stopped goes on after the files it already has.
            if !update::local_matches(&tmp, sha) {
                self.get(
                    path,
                    &tmp,
                    &|n| progress(done + n.min(size), total, path),
                    stopped,
                )?;
                if !update::local_matches(&tmp, sha) {
                    let _ = std::fs::remove_file(&tmp);
                    return Err(format!("{path} arrived damaged; try again"));
                }
            }
            done += size;
            progress(done, total, path);
            ready.push((tmp, util::join_slash(&dest, path)));
        }
        for (from, to) in ready {
            util::ensure_parent(&to).map_err(|e| e.to_string())?;
            if to.exists() {
                std::fs::remove_file(&to).map_err(|e| format!("{}: {e}", to.display()))?;
            }
            std::fs::rename(&from, &to).map_err(|e| format!("{}: {e}", to.display()))?;
        }
        let _ = std::fs::remove_dir_all(&work);
        Ok(())
    }

    fn get(
        &self,
        path: &str,
        to: &Path,
        progress: &dyn Fn(u64),
        stopped: &dyn Fn() -> bool,
    ) -> Result<(), String> {
        util::ensure_parent(to).map_err(|e| e.to_string())?;
        let url = self.url(path);
        let mut ch = update::curl_cmd(&update::public_remote(self.repo), &url, None, false)
            .arg("-o")
            .arg(to)
            .stdout(Stdio::null())
            .stderr(Stdio::piped())
            .spawn()
            .map_err(|e| format!("could not run curl (it is part of Windows 10 and 11): {e}"))?;
        let ok = loop {
            if stopped() {
                let _ = ch.kill();
                let _ = ch.wait();
                let _ = std::fs::remove_file(to);
                return Err("cancelled".into());
            }
            match ch.try_wait() {
                Ok(Some(st)) => break st.success(),
                Ok(None) => {}
                Err(e) => return Err(e.to_string()),
            }
            progress(std::fs::metadata(to).map(|m| m.len()).unwrap_or(0));
            std::thread::sleep(std::time::Duration::from_millis(150));
        };
        if ok {
            return Ok(());
        }
        let mut msg = Vec::new();
        if let Some(mut e) = ch.stderr.take() {
            let _ = std::io::Read::read_to_end(&mut e, &mut msg);
        }
        let _ = std::fs::remove_file(to);
        Err(update::http_err(&url, &msg).to_string())
    }
}

/// The names of the graphics cards in this PC.
pub fn graphics_cards() -> Vec<String> {
    #[cfg(windows)]
    {
        let ps = "Get-CimInstance Win32_VideoController | ForEach-Object { $_.Name }";
        let out = util::capture(std::process::Command::new("powershell").args([
            "-NoProfile",
            "-Command",
            ps,
        ]));
        out.unwrap_or_default()
            .lines()
            .map(|l| l.trim().to_string())
            // Virtual screens are listed there too.
            .filter(|l| {
                ["NVIDIA", "AMD", "Radeon", "Intel"]
                    .iter()
                    .any(|m| l.contains(m))
            })
            .collect()
    }
    #[cfg(not(windows))]
    Vec::new()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn kits_hold_what_cmake_looks_for() {
        let c = concat!(env!("CARGO_MANIFEST_DIR"), "/../ps3recomp/CMakeLists.txt");
        let c = std::fs::read_to_string(c).unwrap();
        for (kit, var) in [(&DLSS, "PS3RECOMP_DLSS_SDK"), (&FSR, "PS3RECOMP_FSR_SDK")] {
            assert!(c.contains(&format!("/../{}\" CACHE PATH", kit.folder)));
            let mut n = 0;
            for part in c.split(&format!("EXISTS \"${{{var}}}/")).skip(1) {
                let path = part.split('"').next().unwrap();
                assert!(kit.files.iter().any(|f| f.0 == path), "{path}");
                n += 1;
            }
            assert!(n > 0, "{var}");
            assert!(kit.files.iter().all(|f| f.1 > 0 && f.2.len() == 40));
        }
    }
}
