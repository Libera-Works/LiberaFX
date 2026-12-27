#pragma once
// Two self-signed certificates made for these tests; their keys were thrown away. They are only text and a SHA-256 here.
#include <string>

namespace preview_test {
inline const std::string certificate =
    "-----BEGIN CERTIFICATE-----\n"
    "MIIBjjCCATOgAwIBAgIUSvyl67LWHVCpd37ZCoQWEqdBSg4wCgYIKoZIzj0EAwIw\n"
    "HDEaMBgGA1UEAwwRTElCRVJBIEZYIFByZXZpZXcwHhcNMjYxMjI3MTk0NjMwWhcN\n"
    "MjYxMjI4MTk0NjMwWjAcMRowGAYDVQQDDBFMSUJFUkEgRlggUHJldmlldzBZMBMG\n"
    "ByqGSM49AgEGCCqGSM49AwEHA0IABAcr9cpUEAtXLKX9Z1XAocDEp2m3me93ifH6\n"
    "ErRLQA+9RimRbWw1cAZ+/rhuYopKXhI/cfCHWMyUqr7Jf6RF6FWjUzBRMB0GA1Ud\n"
    "DgQWBBQ/aydLJ0MNNetNSSO8uszYtVAzUTAfBgNVHSMEGDAWgBQ/aydLJ0MNNetN\n"
    "SSO8uszYtVAzUTAPBgNVHRMBAf8EBTADAQH/MAoGCCqGSM49BAMCA0kAMEYCIQDq\n"
    "JtYNeS23JGT6Id7TXQYGwpQG24IjRoz0EcdAHnuirQIhAOtfNTgRoIZBrU5ojuuz\n"
    "cORMQZGOWTa4Wamix/DlFePz\n"
    "-----END CERTIFICATE-----\n";
inline const std::string fingerprint = "8d1aeff23689927d804b5030330d2beab388c26082f0386c93864f4c7b110fe9";
inline const std::string otherCertificate =
    "-----BEGIN CERTIFICATE-----\n"
    "MIIBjjCCATOgAwIBAgIUHyeheIms2LSHqn8SpBe574WzB3IwCgYIKoZIzj0EAwIw\n"
    "HDEaMBgGA1UEAwwRTElCRVJBIEZYIFByZXZpZXcwHhcNMjYxMjI3MTk0NjMwWhcN\n"
    "MjYxMjI4MTk0NjMwWjAcMRowGAYDVQQDDBFMSUJFUkEgRlggUHJldmlldzBZMBMG\n"
    "ByqGSM49AgEGCCqGSM49AwEHA0IABEziahxNJAh+5uOQ1wL/1mkrBjA6y+ODqV9Q\n"
    "2fuUyZJjlm5xyKtAc6Bi+lsBO8xXaTDp0LFLxupuO5vCgHZg1pajUzBRMB0GA1Ud\n"
    "DgQWBBR+On/tGH6alLh9Io15lA/RqINaQjAfBgNVHSMEGDAWgBR+On/tGH6alLh9\n"
    "Io15lA/RqINaQjAPBgNVHRMBAf8EBTADAQH/MAoGCCqGSM49BAMCA0kAMEYCIQCp\n"
    "OGf3kbAVrIl3FHyhzQ7w/em60+36e+lDG1hqyauQdAIhAIYG/P4+ReARdQ/Sk07k\n"
    "Zibi0K4FkV1nXmVPo4nTukF2\n"
    "-----END CERTIFICATE-----\n";
inline const std::string otherFingerprint = "607e070f3b18688b8215193d9ec325f0264bcc29c08e4d5962ec738bea97b3c0";
inline const std::string token = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

inline auto invitation(const std::string& print = fingerprint, const std::string& host = "127.0.0.1") -> std::string
{
    return "{\"type\":\"liberafx_preview_connection\",\"version\":1,\"host\":\"" + host + "\",\"port\":8766,\"accessToken\":\"" +
        token + "\",\"certificateFingerprint\":\"" + print + "\"}";
}
} // namespace preview_test
