// Identity of the Danji Cam virtual camera, shared by the app (which creates the
// camera with MFCreateVirtualCamera, M4.3) and danjicam_vcam.dll (the media
// source the Frame Server loads). Strings only, so this header needs no Windows
// headers; convert with CLSIDFromString.
#pragma once

namespace danji::vcam {

// CLSID of the media source, registered under HKLM by tools/vcam/register.ps1.
// (The P3/P4 prototype used {2CEAB0D0-...}; this one is distinct.)
inline constexpr wchar_t kSourceClsid[] = L"{C08FF463-D140-4C9F-AD8D-B5872F05A6BB}";

// Windows lists it as "Danji Cam (Windows Virtual Camera)" (P4 finding 2).
inline constexpr wchar_t kFriendlyName[] = L"Danji Cam";

// UINT32 camera attribute: the app's session id, so the source (session 0) opens
// the transport in the right session namespace.
inline constexpr wchar_t kSessionAttribute[] = L"{8202D8D6-EB76-4DE1-B9AE-607FB22BCB7F}";

// String camera attribute, tests only: a suffix for the transport object names
// (TransportWriterOptions::nameSuffix). At most 32 characters of [A-Za-z0-9._].
inline constexpr wchar_t kNameSuffixAttribute[] = L"{8202D8D6-EB76-4DE1-B9AE-607FB22BCB80}";

}  // namespace danji::vcam
