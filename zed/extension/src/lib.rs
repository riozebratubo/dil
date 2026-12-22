//! DIL for Zed: starts `dilc --lsp` for .dil, .req, .qry and .nav files.
//!
//! Everything else the extension gives (highlighting, outline, brackets,
//! indentation, C++ and SQL inside native blocks and queries) is queries and
//! grammars under languages/; this is only the language server's launcher.
//!
//! Where dilc is: the project's `.zed/settings.json` says (zed/install.ps1
//! writes it), as `lsp.dilc.binary.path`; failing that, a `dilc` on PATH.

use zed_extension_api::{self as zed, settings::LspSettings, LanguageServerId, Result};

struct DilExtension;

impl zed::Extension for DilExtension {
    fn new() -> Self {
        DilExtension
    }

    fn language_server_command(
        &mut self,
        language_server_id: &LanguageServerId,
        worktree: &zed::Worktree,
    ) -> Result<zed::Command> {
        let binary = LspSettings::for_worktree(language_server_id.as_ref(), worktree)
            .ok()
            .and_then(|settings| settings.binary);

        let command = binary
            .as_ref()
            .and_then(|b| b.path.clone())
            .or_else(|| worktree.which("dilc"))
            .ok_or_else(|| {
                "dilc was not found. Run zed/install.ps1 in the DIL repository (it writes the path \
                 into .zed/settings.json), or put dilc on PATH."
                    .to_string()
            })?;

        let args = binary
            .and_then(|b| b.arguments)
            .unwrap_or_else(|| vec!["--lsp".to_string()]);

        Ok(zed::Command {
            command,
            args,
            env: worktree.shell_env(),
        })
    }

    // `lsp.dilc.initialization_options` in settings, handed to the server as is:
    // style, requests, queries, argbColors, regex, controls (see zed/README.md).
    fn language_server_initialization_options(
        &mut self,
        language_server_id: &LanguageServerId,
        worktree: &zed::Worktree,
    ) -> Result<Option<zed::serde_json::Value>> {
        Ok(LspSettings::for_worktree(language_server_id.as_ref(), worktree)
            .ok()
            .and_then(|settings| settings.initialization_options))
    }
}

zed::register_extension!(DilExtension);
