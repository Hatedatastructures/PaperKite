# PaperKite Shell Integration for bash / zsh (non-invasive, OSC 633 + OSC 133;D + OSC 7)
__pk_nonce="${PAPERKITE_SHELL_NONCE:-}"
unset PAPERKITE_SHELL_NONCE
__pk_escape() {
  printf '%s' "$1" | sed -e 's/\\/\\\\/g' -e 's/;/\\x3b/g' -e ':a;N;$!ba;s/\n/\\x0a/g'
}
__pk_prompt_cmd() {
  local rc=$?
  local cwd
  cwd="$(__pk_escape "$PWD")"
  printf '\033]633;D;%d\007\033]133;D;%d\007' "$rc" "$rc"
  printf '\033]633;P;Cwd=%s\007' "$cwd"
  printf '\033]633;P;IsWindows=False\007'
  printf '\033]633;A\007'
  return $rc
}
if [ -n "${BASH_VERSION:-}" ]; then
  PROMPT_COMMAND="__pk_prompt_cmd${PROMPT_COMMAND:+;$PROMPT_COMMAND}"
  PS1="${PS1:-\u@\h:\w\$ }\[\033]633;B\007\]"
  __pk_preexec() {
    local cmd
    cmd="$(__pk_escape "$BASH_COMMAND")"
    printf '\033]633;E;%s;%s\007\033]633;C\007' "$cmd" "$__pk_nonce"
  }
elif [ -n "${ZSH_VERSION:-}" ]; then
  autoload -Uz add-zsh-hook
  __pk_precmd() { __pk_prompt_cmd; }
  __pk_zsh_preexec() {
    local cmd
    cmd="$(__pk_escape "$1")"
    printf '\033]633;E;%s;%s\007\033]633;C\007' "$cmd" "$__pk_nonce"
  }
  add-zsh-hook precmd __pk_precmd
  add-zsh-hook preexec __pk_zsh_preexec
fi
