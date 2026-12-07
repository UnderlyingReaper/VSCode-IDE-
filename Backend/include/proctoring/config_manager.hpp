#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "common/binary_records.hpp"
#include "json.hpp"
#include "storage/binary_manager.hpp"

namespace include::proctoring
{
    class ConfigManager
    {
        private:
        std::string filePath_;
        ConfigRecord config_{};
        bool initialized_ = false;

        static ConfigRecord makeDefaultConfig()
        {
            ConfigRecord cfg{};
            std::memset(&cfg, 0, sizeof(cfg));
            cfg.require_admin_approval = 1;
            cfg.strict_screen_lock_mode = 1;
            cfg.enforce_subnet_network_lock = 1;
            cfg.workspace_lock_readonly = 0;
            cfg.max_edits_per_window = 60;
            cfg.rate_limit_window_sec = 60;
            cfg.strict_dsa_linter_enabled = 1;
            cfg.github_sync_and_bots_mode = 1;
            storage::copyFixedString(cfg.allowed_subnet_prefix, sizeof(cfg.allowed_subnet_prefix), "127.0.0.");
            storage::copyFixedString(cfg.github_repo_slug, sizeof(cfg.github_repo_slug), "");
            storage::copyFixedString(cfg.github_pat, sizeof(cfg.github_pat), "");
            return cfg;
        }

        static bool parseBoolField(const nlohmann::json& body, const char* key, uint8_t& target, std::string& errorMsg)
        {
            if (!body.contains(key)) return true;
            const auto& val = body.at(key);
            if (!val.is_boolean())
            {
                errorMsg = std::string("Field '") + key + "' must be a boolean";
                return false;
            }
            target = val.get<bool>() ? 1 : 0;
            return true;
        }

        static bool parseUintField(const nlohmann::json& body,
                                   const char* key,
                                   uint32_t minVal,
                                   uint32_t maxVal,
                                   uint32_t& target,
                                   std::string& errorMsg)
        {
            if (!body.contains(key)) return true;
            const auto& val = body.at(key);
            if (!val.is_number_integer())
            {
                errorMsg = std::string("Field '") + key + "' must be an integer";
                return false;
            }
            const int64_t num = val.get<int64_t>();
            if (num < static_cast<int64_t>(minVal) || num > static_cast<int64_t>(maxVal))
            {
                errorMsg = std::string("Field '") + key + "' must be between " +
                           std::to_string(minVal) + " and " + std::to_string(maxVal);
                return false;
            }
            target = static_cast<uint32_t>(num);
            return true;
        }

        public:
        ConfigManager() = default;

        void init(const std::string& path)
        {
            filePath_ = path;
            std::vector<ConfigRecord> records = storage::readAllRecords<ConfigRecord>(filePath_);
            if (records.empty())
            {
                config_ = makeDefaultConfig();
                storage::appendRecord<ConfigRecord>(filePath_, config_);
            }
            else
            {
                config_ = records[0];
            }
            storage::setPrivateFilePermissions(filePath_);
            initialized_ = true;
        }

        bool isInitialized() const { return initialized_; }

        const ConfigRecord& get() const { return config_; }

        nlohmann::json toPublicJson() const
        {
            const uint32_t maxEdits = config_.max_edits_per_window;
            const uint32_t windowSec = config_.rate_limit_window_sec;
            const uint32_t botMode = config_.github_sync_and_bots_mode;
            const std::string subnet = storage::readFixedString(config_.allowed_subnet_prefix, sizeof(config_.allowed_subnet_prefix));
            const std::string slug = storage::readFixedString(config_.github_repo_slug, sizeof(config_.github_repo_slug));
            const std::string pat = storage::readFixedString(config_.github_pat, sizeof(config_.github_pat));

            return nlohmann::json{
                {"require_admin_approval", config_.require_admin_approval != 0},
                {"strict_screen_lock_mode", config_.strict_screen_lock_mode != 0},
                {"enforce_subnet_network_lock", config_.enforce_subnet_network_lock != 0},
                {"workspace_lock_readonly", config_.workspace_lock_readonly != 0},
                {"max_edits_per_window", maxEdits},
                {"rate_limit_window_sec", windowSec},
                {"strict_dsa_linter_enabled", config_.strict_dsa_linter_enabled != 0},
                {"github_sync_and_bots_mode", botMode},
                {"allowed_subnet_prefix", subnet},
                {"github_repo_slug", slug},
                {"has_github_pat", !pat.empty()}
            };
        }

        nlohmann::json toStudentPolicyJson() const
        {
            return nlohmann::json{
                {"workspace_lock_readonly", config_.workspace_lock_readonly != 0},
                {"strict_screen_lock_mode", config_.strict_screen_lock_mode != 0},
                {"strict_dsa_linter_enabled", config_.strict_dsa_linter_enabled != 0}
            };
        }

        bool applyUpdate(const nlohmann::json& body, std::string& errorMsg)
        {
            if (!body.is_object())
            {
                errorMsg = "Request body must be a JSON object";
                return false;
            }

            ConfigRecord next = config_;

            if (!parseBoolField(body, "require_admin_approval", next.require_admin_approval, errorMsg)) return false;
            if (!parseBoolField(body, "strict_screen_lock_mode", next.strict_screen_lock_mode, errorMsg)) return false;
            if (!parseBoolField(body, "enforce_subnet_network_lock", next.enforce_subnet_network_lock, errorMsg)) return false;
            if (!parseBoolField(body, "workspace_lock_readonly", next.workspace_lock_readonly, errorMsg)) return false;
            if (!parseBoolField(body, "strict_dsa_linter_enabled", next.strict_dsa_linter_enabled, errorMsg)) return false;

            // Copy packed uint32_t members to aligned locals before binding references.
            uint32_t maxEdits = next.max_edits_per_window;
            uint32_t windowSec = next.rate_limit_window_sec;
            uint32_t botMode = next.github_sync_and_bots_mode;

            if (!parseUintField(body, "max_edits_per_window", 1, 100000, maxEdits, errorMsg)) return false;
            if (!parseUintField(body, "rate_limit_window_sec", 1, 86400, windowSec, errorMsg)) return false;
            if (!parseUintField(body, "github_sync_and_bots_mode", 0, 1000, botMode, errorMsg)) return false;

            next.max_edits_per_window = maxEdits;
            next.rate_limit_window_sec = windowSec;
            next.github_sync_and_bots_mode = botMode;

            if (body.contains("allowed_subnet_prefix"))
            {
                if (!body.at("allowed_subnet_prefix").is_string())
                {
                    errorMsg = "Field 'allowed_subnet_prefix' must be a string";
                    return false;
                }
                const std::string val = body.at("allowed_subnet_prefix").get<std::string>();
                if (val.size() >= sizeof(next.allowed_subnet_prefix))
                {
                    errorMsg = "Field 'allowed_subnet_prefix' exceeds max length (31)";
                    return false;
                }
                storage::copyFixedString(next.allowed_subnet_prefix, sizeof(next.allowed_subnet_prefix), val);
            }

            if (body.contains("github_repo_slug"))
            {
                if (!body.at("github_repo_slug").is_string())
                {
                    errorMsg = "Field 'github_repo_slug' must be a string";
                    return false;
                }
                const std::string val = body.at("github_repo_slug").get<std::string>();
                if (val.size() >= sizeof(next.github_repo_slug))
                {
                    errorMsg = "Field 'github_repo_slug' exceeds max length (63)";
                    return false;
                }
                storage::copyFixedString(next.github_repo_slug, sizeof(next.github_repo_slug), val);
            }

            if (body.contains("clear_github_pat"))
            {
                if (!body.at("clear_github_pat").is_boolean())
                {
                    errorMsg = "Field 'clear_github_pat' must be a boolean";
                    return false;
                }
                if (body.at("clear_github_pat").get<bool>())
                {
                    storage::copyFixedString(next.github_pat, sizeof(next.github_pat), "");
                }
            }

            if (body.contains("github_pat"))
            {
                if (!body.at("github_pat").is_string())
                {
                    errorMsg = "Field 'github_pat' must be a string";
                    return false;
                }
                const std::string val = body.at("github_pat").get<std::string>();
                if (val.size() >= sizeof(next.github_pat))
                {
                    errorMsg = "Field 'github_pat' exceeds max length (127)";
                    return false;
                }
                if (!val.empty())
                {
                    storage::copyFixedString(next.github_pat, sizeof(next.github_pat), val);
                }
            }

            if (!storage::updateRecordAt<ConfigRecord>(filePath_, 0, next))
            {
                errorMsg = "Failed to persist config update to disk";
                return false;
            }

            config_ = next;
            return true;
        }
    };
}
