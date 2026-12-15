// Lint fixture (never compiled): check_banned_apis.ps1 must reject this file.
void seededViolation() {
    SetWindowsHookExW(WH_KEYBOARD_LL, nullptr, nullptr, 0);
}
