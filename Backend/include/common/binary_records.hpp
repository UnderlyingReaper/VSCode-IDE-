#pragma once

#include <cstdint>
#include <cstring>

// ============================================================================
// CodeForge Shared Binary Records (`common/binary_records.hpp`)
// ============================================================================
// GOLDEN RULE OF BINARY FILES IN C++:
//   NEVER put `std::string`, `std::vector`, or pointers inside a struct that
//   you write directly to disk with `file.write((char*)&record, sizeof(record))`!
//   Why? Because `std::string` only stores a memory pointer on the heap —
//   writing it to disk saves a dead memory address, causing a crash on reload!
//
//   Instead, ALWAYS use fixed-size `char name[N]` arrays and fixed-width ints
//   (`uint32_t`, `uint64_t`, `uint8_t`), just like `TTDBHeader` in Project01!
// ============================================================================

#pragma pack(push, 1) // Prevents compiler padding so header is EXACTLY 12 bytes!

// 1. Mandatory 12-Byte Header at byte offset 0 of EVERY .bin file
struct CFRGHeader {
    char     magic[4];      // 4 bytes: Must be {'C', 'F', 'R', 'G'}
    uint32_t version;       // 4 bytes: Schema version (e.g., 1)
    uint32_t record_count;  // 4 bytes: Number of fixed-size records stored
};
static_assert(sizeof(CFRGHeader) == 12, "CFRGHeader must be exactly 12 bytes!");

// 2. config.bin — Stores the 8 Live Control Panel Settings (1 record total)
struct ConfigRecord {
    uint8_t  require_admin_approval;      // Default: 1 (true)
    uint8_t  strict_screen_lock_mode;     // Default: 1 (true)
    uint8_t  enforce_subnet_network_lock; // Default: 1 (true)
    uint8_t  workspace_lock_readonly;     // Default: 0 (false)
    uint32_t max_edits_per_window;        // Default: 60 actions (X)
    uint32_t rate_limit_window_sec;       // Default: 60 seconds (Y)
    uint8_t  strict_dsa_linter_enabled;   // Default: 1 (true)
    uint32_t github_sync_and_bots_mode;   // Default: 1
    char     allowed_subnet_prefix[32];   // e.g., "127.0.0." or "192.168.1."
    char     github_repo_slug[64];        // e.g., "owner/repo" (optional)
    char     github_pat[128];             // Optional Personal Access Token
};
static_assert(sizeof(ConfigRecord) == 241, "ConfigRecord must be exactly 241 bytes!");

// 3. users.bin — Fixed-size Student / TA Account Record
//    O(1) byte offset of n-th user = sizeof(CFRGHeader) + n * sizeof(UserRecord)
enum ApprovalStatus : uint8_t {
    STATUS_PENDING_APPROVAL = 0,
    STATUS_APPROVED         = 1,
    STATUS_LOCKED_OUT       = 2
};

enum UserRole : uint8_t {
    ROLE_STUDENT = 0,
    ROLE_ADMIN   = 1
};

struct UserRecord {
    uint32_t user_id;              // 0-based sequential index for O(1) seek
    char     username[32];         // Roll number or username (e.g., "BSCS25067")
    char     password_hash[65];    // Salted hash hex string + null terminator
    uint8_t  role;                 // UserRole (0 = Student, 1 = TA/Admin)
    uint8_t  approval_status;      // ApprovalStatus (0 = Pending, 1 = Approved, 2 = Locked)
    uint8_t  is_screen_locked;     // 1 if red-screen locked due to violation
    uint32_t violation_count;      // Total tab-switch / fullscreen / subnet violations
    char     bound_ip[46];         // IPv4/IPv6 string bound at login
    uint32_t passed_tests;         // Used for roster sorting / optional leaderboard
    uint32_t lines_committed;      // Used for roster sorting / optional leaderboard
};
static_assert(sizeof(UserRecord) == 162, "UserRecord must be exactly 162 bytes!");

// 4. files.bin — Fixed-size Workspace File / Folder Metadata Record
struct FileRecord {
    uint32_t file_id;
    int32_t  parent_id;            // -1 for root directory
    uint8_t  is_folder;            // 1 = folder, 0 = .cpp/.h file
    uint8_t  is_deleted;           // Soft-delete tombstone flag (0 = active, 1 = deleted)
    char     name[64];             // e.g., "main.cpp" or "src"
    char     disk_rel_path[192];   // Relative path inside workspace_files/
    uint32_t size_bytes;
    uint32_t line_count;
    uint64_t updated_at_epoch;
};
static_assert(sizeof(FileRecord) == 282, "FileRecord must be exactly 282 bytes!");

// 5. issues.bin — Local Issue / TA Proctor Alert Record (+ GitHub Sync ID)
struct IssueRecord {
    uint32_t issue_id;
    int32_t  github_issue_number;  // -1 if local-only, >0 when synced to GitHub
    uint8_t  severity;             // 1-100 priority score for Max-Heap triage
    uint8_t  is_open;              // 1 = open, 0 = resolved/closed
    uint8_t  is_proctor_alert;     // 1 = exam violation alert, 0 = code bug issue
    char     author[32];
    char     title[128];
    char     body[256];
    uint64_t created_at_epoch;
};
static_assert(sizeof(IssueRecord) == 435, "IssueRecord must be exactly 435 bytes!");

// 6. blacklist.bin — Banned STL / Network Tokens for Bloom Filter + Hash Check
struct BlacklistRecord {
    uint32_t token_id;
    uint8_t  is_active;
    char     token[64];            // e.g., "std::stack", "<sys/socket.h>", "system("
    char     reason[128];          // Message shown to student when blocked
};
static_assert(sizeof(BlacklistRecord) == 197, "BlacklistRecord must be exactly 197 bytes!");

// 7. audit.bin — Tamper-Evident Doubly Linked List Node (390 bytes packed)
struct AuditRecord {
    uint32_t event_id;           // 0-based sequential index
    uint64_t timestamp_epoch;    // Unix epoch seconds
    char     actor[32];          // Username or "SYSTEM"
    char     event_type[24];     // e.g., "APPROVED", "VIOLATION", "LOCKED", "UNLOCKED"
    char     details[192];       // Human-readable context
    char     prev_hash[65];      // 64-char hex SHA-256 of previous node + '\0'
    char     curr_hash[65];      // 64-char hex SHA-256 of this node + '\0'
};
static_assert(sizeof(AuditRecord) == 390, "AuditRecord must be exactly 390 bytes!");

#pragma pack(pop)
