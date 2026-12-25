#pragma once

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <regex>
#include <stack>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "common/binary_records.hpp"
#include "editor/dependency_graph.hpp"
#include "editor/directory_tree.hpp"
#include "editor/editor_buffer.hpp"
#include "json.hpp"
#include "proctoring/linter_guard.hpp"

// ============================================================================
// Sandboxed g++ Compiler & Execution Runner (gpp_runner.hpp)
// Powers: Non-shell fork/execvp + setrlimit sandbox, DSA #2 Call Stack,
//         and DSA #8 Watch Window Map.
// Owned by Person A (Abdullah Saeed)
// ============================================================================

namespace include::compiler
{
    struct CallFrame
    {
        std::string function;
        std::string file;
        uint32_t line = 0;
    };

    struct CompileResult
    {
        bool ok = false;
        int httpStatus = 200;
        std::string errorCode;
        std::string errorMessage;
        nlohmann::json data = nlohmann::json::object();
    };

    class GppRunner
    {
    public:
        static constexpr size_t MAX_OUTPUT_BYTES = 65536;
        static constexpr int DEFAULT_TIMEOUT_MS = 2000;

    private:
        struct ProcessOutcome
        {
            bool started = false;
            bool timedOut = false;
            int exitCode = -1;
            std::string stdoutStr;
            std::string stderrStr;
        };

        struct TempSandboxDir
        {
            std::filesystem::path dir;

            TempSandboxDir()
            {
                static std::atomic<uint64_t> seq{0};
                const uint64_t id = ++seq;
#ifndef _WIN32
                const uint64_t pid = static_cast<uint64_t>(::getpid());
#else
                const uint64_t pid = 0;
#endif
                dir = std::filesystem::temp_directory_path() /
                      ("codeforge_compile_" + std::to_string(pid) + "_" + std::to_string(id));
                std::error_code ec;
                std::filesystem::remove_all(dir, ec);
                std::filesystem::create_directories(dir, ec);
#ifndef _WIN32
                ::chmod(dir.c_str(), S_IRWXU);
#endif
            }

            ~TempSandboxDir()
            {
                std::error_code ec;
                std::filesystem::remove_all(dir, ec);
            }
        };

        static bool isCompilableSource(const std::string& relPath)
        {
            std::string ext = std::filesystem::path(relPath).extension().string();
            for (char& ch : ext)
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            return ext == ".cpp" || ext == ".cc" || ext == ".cxx";
        }

        static std::string readActiveFileContent(const FileRecord& rec,
                                                 const editor::DirectoryTree& tree,
                                                 const editor::EditorBufferManager& editor)
        {
            const auto& buffers = editor.getAllBuffers();
            auto it = buffers.find(rec.file_id);
            if (it != buffers.end())
            {
                std::string out;
                const auto& lines = it->second.lines;
                for (size_t i = 0; i < lines.size(); ++i)
                {
                    out += lines[i];
                    if (i + 1 < lines.size())
                        out += '\n';
                }
                return out;
            }

            std::ifstream in(tree.resolveFilePath(rec.file_id), std::ios::binary);
            if (!in.is_open()) return "";
            return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }

        static std::string trimCopy(const std::string& s)
        {
            size_t start = 0;
            while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start])))
                ++start;
            size_t end = s.size();
            while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1])))
                --end;
            return s.substr(start, end - start);
        }

        static nlohmann::json parseCompilerErrors(const std::string& stderrText)
        {
            nlohmann::json errors = nlohmann::json::array();
            static const std::regex diagRe(
                R"(^(.+?):(\d+):(\d+):\s*(fatal error|error|warning):\s*(.+)$)");

            size_t pos = 0;
            while (pos <= stderrText.size())
            {
                const size_t nl = stderrText.find('\n', pos);
                std::string line = (nl == std::string::npos)
                                       ? stderrText.substr(pos)
                                       : stderrText.substr(pos, nl - pos);
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();

                std::smatch m;
                if (std::regex_match(line, m, diagRe))
                {
                    std::string file = m[1].str();
                    if (file.rfind("./", 0) == 0)
                        file = file.substr(2);
                    const uint32_t lineNo = static_cast<uint32_t>(std::stoul(m[2].str()));
                    const uint32_t colNo = static_cast<uint32_t>(std::stoul(m[3].str()));
                    std::string sev = m[4].str();
                    if (sev == "fatal error") sev = "error";
                    errors.push_back(nlohmann::json{
                        {"file", file},
                        {"line", lineNo},
                        {"col", colNo},
                        {"severity", sev},
                        {"message", trimCopy(m[5].str())}
                    });
                }

                if (nl == std::string::npos) break;
                pos = nl + 1;
            }
            return errors;
        }

        static void populateDebugState(const std::string& targetRel,
                                       const std::string& targetCode,
                                       bool compileSuccess,
                                       bool runSuccess,
                                       int exitCode,
                                       nlohmann::json& outCallStack,
                                       nlohmann::json& outWatchVars)
        {
            outCallStack = nlohmann::json::array();
            outWatchVars = nlohmann::json::object();
            if (!compileSuccess) return;

            // DSA #2: Stack of detected call frames (entry main + helper calls)
            std::stack<CallFrame> callStack;
            static const std::regex fnDefRe(
                R"(^\s*(?:inline\s+|static\s+|virtual\s+|constexpr\s+)?[A-Za-z_][A-Za-z0-9_:<>*&\s]+\s+([A-Za-z_][A-Za-z0-9_]*)\s*\([^;]*\)\s*\{?)");
            static const std::regex varInitRe(
                R"(^\s*(?:const\s+)?(?:int|long|short|size_t|uint32_t|uint64_t|double|float|bool|char|std::string|auto)\s+([A-Za-z_][A-Za-z0-9_]*)\s*=\s*([^;]+);)");

            // DSA #8: Hash table watch variables
            std::unordered_map<std::string, std::string> watchMap;
            std::unordered_map<std::string, uint32_t> functionLines;

            uint32_t lineNo = 0;
            size_t pos = 0;
            while (pos <= targetCode.size())
            {
                const size_t nl = targetCode.find('\n', pos);
                std::string line = (nl == std::string::npos)
                                       ? targetCode.substr(pos)
                                       : targetCode.substr(pos, nl - pos);
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                ++lineNo;

                std::smatch fm;
                if (std::regex_match(line, fm, fnDefRe))
                {
                    const std::string fn = fm[1].str();
                    if (fn != "if" && fn != "for" && fn != "while" && fn != "switch" && fn != "catch")
                    {
                        if (functionLines.count(fn) == 0)
                            functionLines[fn] = lineNo;
                    }
                }

                std::smatch vm;
                if (std::regex_search(line, vm, varInitRe) && watchMap.size() < 24)
                {
                    watchMap[vm[1].str()] = trimCopy(vm[2].str());
                }

                if (nl == std::string::npos) break;
                pos = nl + 1;
            }

            if (functionLines.count("main") > 0)
            {
                callStack.push(CallFrame{"main", targetRel, functionLines["main"]});
            }
            for (const auto& [fn, ln] : functionLines)
            {
                if (fn != "main" && callStack.size() < 8)
                {
                    callStack.push(CallFrame{fn, targetRel, ln});
                }
            }

            std::vector<CallFrame> frames;
            while (!callStack.empty())
            {
                frames.push_back(std::move(callStack.top()));
                callStack.pop();
            }
            std::reverse(frames.begin(), frames.end());
            for (const auto& fr : frames)
            {
                outCallStack.push_back(nlohmann::json{
                    {"function", fr.function},
                    {"file", fr.file},
                    {"line", fr.line}
                });
            }

            watchMap["_status"] = runSuccess ? "exited(0)" : ("exited(" + std::to_string(exitCode) + ")");
            for (const auto& [k, v] : watchMap)
            {
                outWatchVars[k] = v;
            }
        }

#ifndef _WIN32
        static void setNonBlocking(int fd)
        {
            const int flags = ::fcntl(fd, F_GETFL, 0);
            if (flags >= 0)
            {
                ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
            }
        }

        static void drainPipeChunk(int fd, std::string& dest, bool& truncated, bool& eof)
        {
            char buf[4096];
            while (true)
            {
                const ssize_t n = ::read(fd, buf, sizeof(buf));
                if (n > 0)
                {
                    const size_t avail = static_cast<size_t>(n);
                    if (dest.size() < MAX_OUTPUT_BYTES)
                    {
                        const size_t take = std::min(avail, MAX_OUTPUT_BYTES - dest.size());
                        dest.append(buf, take);
                        if (take < avail)
                            truncated = true;
                    }
                    else
                    {
                        truncated = true;
                    }
                }
                else if (n == 0)
                {
                    eof = true;
                    break;
                }
                else
                {
                    if (errno == EINTR) continue;
                    if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                    eof = true;
                    break;
                }
            }
        }

        static ProcessOutcome runPosixProcess(const std::filesystem::path& workDir,
                                              const std::vector<std::string>& args,
                                              const std::filesystem::path& stdinFile,
                                              int timeoutMs,
                                              bool applyStrictSandboxLimits)
        {
            ProcessOutcome outcome;
            int outPipe[2]{-1, -1};
            int errPipe[2]{-1, -1};
            if (::pipe(outPipe) != 0)
                return outcome;
            if (::pipe(errPipe) != 0)
            {
                ::close(outPipe[0]);
                ::close(outPipe[1]);
                return outcome;
            }

            const pid_t pid = ::fork();
            if (pid < 0)
            {
                ::close(outPipe[0]);
                ::close(outPipe[1]);
                ::close(errPipe[0]);
                ::close(errPipe[1]);
                return outcome;
            }

            if (pid == 0)
            {
                ::setpgid(0, 0);
                if (::chdir(workDir.c_str()) != 0)
                    ::_exit(126);

                int inFd = stdinFile.empty()
                               ? ::open("/dev/null", O_RDONLY)
                               : ::open(stdinFile.c_str(), O_RDONLY);
                if (inFd < 0)
                    inFd = ::open("/dev/null", O_RDONLY);
                if (inFd >= 0)
                {
                    ::dup2(inFd, STDIN_FILENO);
                    ::close(inFd);
                }

                ::dup2(outPipe[1], STDOUT_FILENO);
                ::dup2(errPipe[1], STDERR_FILENO);
                ::close(outPipe[0]);
                ::close(outPipe[1]);
                ::close(errPipe[0]);
                ::close(errPipe[1]);

                struct rlimit rlCore{0, 0};
                ::setrlimit(RLIMIT_CORE, &rlCore);

                if (applyStrictSandboxLimits)
                {
                    struct rlimit rlAs{256ULL * 1024ULL * 1024ULL, 256ULL * 1024ULL * 1024ULL};
                    struct rlimit rlCpu{2, 2};
                    struct rlimit rlFsize{1ULL * 1024ULL * 1024ULL, 1ULL * 1024ULL * 1024ULL};
                    struct rlimit rlNproc{32, 32};
                    ::setrlimit(RLIMIT_AS, &rlAs);
                    ::setrlimit(RLIMIT_CPU, &rlCpu);
                    ::setrlimit(RLIMIT_FSIZE, &rlFsize);
                    ::setrlimit(RLIMIT_NPROC, &rlNproc);
                }
                else
                {
                    struct rlimit rlCpu{3, 3};
                    struct rlimit rlFsize{16ULL * 1024ULL * 1024ULL, 16ULL * 1024ULL * 1024ULL};
                    ::setrlimit(RLIMIT_CPU, &rlCpu);
                    ::setrlimit(RLIMIT_FSIZE, &rlFsize);
                }

                std::vector<char*> argv;
                argv.reserve(args.size() + 1);
                for (const std::string& a : args)
                    argv.push_back(const_cast<char*>(a.c_str()));
                argv.push_back(nullptr);

                ::execvp(argv[0], argv.data());
                ::_exit(127);
            }

            outcome.started = true;
            ::close(outPipe[1]);
            ::close(errPipe[1]);
            setNonBlocking(outPipe[0]);
            setNonBlocking(errPipe[0]);

            bool outEof = false;
            bool errEof = false;
            bool outTrunc = false;
            bool errTrunc = false;
            bool reaped = false;
            int status = 0;

            const auto startTime = std::chrono::steady_clock::now();

            while (!outEof || !errEof || !reaped)
            {
                if (!reaped)
                {
                    const pid_t w = ::waitpid(pid, &status, WNOHANG);
                    if (w == pid)
                        reaped = true;
                }

                const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - startTime).count();

                if (!reaped && elapsedMs >= timeoutMs)
                {
                    outcome.timedOut = true;
                    ::kill(-pid, SIGKILL);
                    ::kill(pid, SIGKILL);
                    ::waitpid(pid, &status, 0);
                    reaped = true;
                }

                struct pollfd fds[2];
                nfds_t nfds = 0;
                if (!outEof)
                {
                    fds[nfds++] = {outPipe[0], POLLIN, 0};
                }
                if (!errEof)
                {
                    fds[nfds++] = {errPipe[0], POLLIN, 0};
                }

                if (nfds > 0)
                {
                    ::poll(fds, nfds, 20);
                    if (!outEof) drainPipeChunk(outPipe[0], outcome.stdoutStr, outTrunc, outEof);
                    if (!errEof) drainPipeChunk(errPipe[0], outcome.stderrStr, errTrunc, errEof);
                }
                else if (!reaped)
                {
                    ::usleep(10000);
                }
            }

            drainPipeChunk(outPipe[0], outcome.stdoutStr, outTrunc, outEof);
            drainPipeChunk(errPipe[0], outcome.stderrStr, errTrunc, errEof);
            ::close(outPipe[0]);
            ::close(errPipe[0]);

            if (outTrunc) outcome.stdoutStr += "\n[stdout truncated at 64 KB]";
            if (errTrunc) outcome.stderrStr += "\n[stderr truncated at 64 KB]";

            if (WIFEXITED(status))
            {
                outcome.exitCode = WEXITSTATUS(status);
            }
            else if (WIFSIGNALED(status))
            {
                const int sig = WTERMSIG(status);
                outcome.exitCode = 128 + sig;
                if (sig == SIGXCPU)
                    outcome.timedOut = true;
            }
            return outcome;
        }
#endif

    public:
        CompileResult compileAndRun(uint32_t fileId,
                                    const std::string& stdinInput,
                                    const ConfigRecord& cfg,
                                    const editor::DirectoryTree& tree,
                                    const editor::EditorBufferManager& editor,
                                    const editor::DependencyGraph& depGraph,
                                    const proctoring::LinterGuard* linterGuard) const
        {
            CompileResult res;
            const FileRecord* targetRec = tree.findRecord(fileId);
            if (!targetRec || targetRec->is_folder != 0)
            {
                res.httpStatus = 404;
                res.errorCode = "NOT_FOUND";
                res.errorMessage = "Source file not found";
                return res;
            }

            std::string targetRel;
            if (!depGraph.getRelPathById(fileId, targetRel))
            {
                targetRel = storage::readFixedString(targetRec->disk_rel_path, sizeof(targetRec->disk_rel_path));
            }
            if (!isCompilableSource(targetRel))
            {
                res.httpStatus = 400;
                res.errorCode = "VALIDATION_ERROR";
                res.errorMessage = "Select a .cpp, .cc, or .cxx file to compile";
                return res;
            }

            // 1. DFS Cycle Detection (#7)
            std::vector<std::string> cyclePath;
            if (depGraph.detectCycleDFS(cyclePath))
            {
                std::string cycleStr;
                for (size_t i = 0; i < cyclePath.size(); ++i)
                {
                    if (i > 0) cycleStr += " -> ";
                    cycleStr += cyclePath[i];
                }
                res.ok = true;
                res.data = nlohmann::json{
                    {"ok", true},
                    {"linter_blocked", false},
                    {"linter_violations", nlohmann::json::array()},
                    {"circular_include", true},
                    {"cycle_path", cyclePath},
                    {"compile_success", false},
                    {"run_success", false},
                    {"timed_out", false},
                    {"stdout", ""},
                    {"stderr", "Circular #include cycle detected: " + cycleStr},
                    {"errors", nlohmann::json::array()},
                    {"call_stack", nlohmann::json::array()},
                    {"watch_vars", nlohmann::json::object()}
                };
                return res;
            }

            // Map active files (rel_path -> content)
            std::unordered_map<std::string, std::string> activeContents;
            for (const FileRecord& rec : tree.getAllRecords())
            {
                if (rec.is_deleted != 0 || rec.is_folder != 0) continue;
                std::string rel;
                if (!depGraph.getRelPathById(rec.file_id, rel))
                    rel = storage::readFixedString(rec.disk_rel_path, sizeof(rec.disk_rel_path));
                if (!rel.empty())
                    activeContents[rel] = readActiveFileContent(rec, tree, editor);
            }

            // 2. Bloom Filter Linter (#12) across target + transitive local #includes
            if (linterGuard)
            {
                std::vector<std::string> scanPaths = depGraph.collectTransitiveIncludesBFS(targetRel);
                if (scanPaths.empty())
                    scanPaths.push_back(targetRel);

                std::vector<std::pair<std::string, std::string>> filesToScan;
                filesToScan.reserve(scanPaths.size());
                for (const std::string& p : scanPaths)
                {
                    auto it = activeContents.find(p);
                    if (it != activeContents.end())
                        filesToScan.emplace_back(p, it->second);
                }

                const auto violations = linterGuard->scanFiles(
                    filesToScan,
                    cfg.strict_dsa_linter_enabled != 0,
                    cfg.enforce_subnet_network_lock != 0);

                if (!violations.empty())
                {
                    nlohmann::json violJson = nlohmann::json::array();
                    for (const auto& v : violations)
                    {
                        violJson.push_back(nlohmann::json{
                            {"file", v.file},
                            {"line", v.line},
                            {"token", v.token},
                            {"reason", v.reason}
                        });
                    }
                    res.ok = true;
                    res.data = nlohmann::json{
                        {"ok", true},
                        {"linter_blocked", true},
                        {"linter_violations", std::move(violJson)},
                        {"circular_include", false},
                        {"cycle_path", nlohmann::json::array()},
                        {"compile_success", false},
                        {"run_success", false},
                        {"timed_out", false},
                        {"stdout", ""},
                        {"stderr", ""},
                        {"errors", nlohmann::json::array()},
                        {"call_stack", nlohmann::json::array()},
                        {"watch_vars", nlohmann::json::object()}
                    };
                    return res;
                }
            }

#ifdef _WIN32
            res.httpStatus = 500;
            res.errorCode = "INTERNAL_ERROR";
            res.errorMessage = "Sandboxed g++ execution requires POSIX/Linux environment";
            return res;
#else
            // 3. Materialize active workspace into isolated temp directory
            TempSandboxDir sandbox;
            for (const auto& [rel, content] : activeContents)
            {
                const std::filesystem::path dst = sandbox.dir / rel;
                if (dst.has_parent_path())
                    std::filesystem::create_directories(dst.parent_path());
                std::ofstream out(dst, std::ios::binary | std::ios::trunc);
                if (!content.empty())
                    out.write(content.data(), static_cast<std::streamsize>(content.size()));
            }

            // 4a. Non-shell compile via fork + execvp
            const std::vector<std::string> compileArgs = {
                "g++", "-std=c++17", "-O0", "-Wall", "-I.", targetRel, "-o", "a.out"
            };
            const ProcessOutcome compileOut =
                runPosixProcess(sandbox.dir, compileArgs, {}, DEFAULT_TIMEOUT_MS, false);

            const bool compileSuccess = compileOut.started && !compileOut.timedOut && compileOut.exitCode == 0;
            const nlohmann::json errorsJson = parseCompilerErrors(compileOut.stderrStr);

            if (!compileSuccess)
            {
                std::string stderrMsg = compileOut.stderrStr;
                if (compileOut.timedOut && stderrMsg.empty())
                    stderrMsg = "Compilation timed out after 2s";

                res.ok = true;
                res.data = nlohmann::json{
                    {"ok", true},
                    {"linter_blocked", false},
                    {"linter_violations", nlohmann::json::array()},
                    {"circular_include", false},
                    {"cycle_path", nlohmann::json::array()},
                    {"compile_success", false},
                    {"run_success", false},
                    {"timed_out", compileOut.timedOut},
                    {"stdout", compileOut.stdoutStr},
                    {"stderr", stderrMsg},
                    {"errors", errorsJson},
                    {"call_stack", nlohmann::json::array()},
                    {"watch_vars", nlohmann::json::object()}
                };
                return res;
            }

            // 4b. Non-shell execution with POSIX setrlimit sandbox + 2s timeout
            const std::filesystem::path stdinFile = sandbox.dir / "__stdin.txt";
            {
                std::ofstream inFile(stdinFile, std::ios::binary | std::ios::trunc);
                if (!stdinInput.empty())
                    inFile.write(stdinInput.data(), static_cast<std::streamsize>(stdinInput.size()));
            }

            const std::vector<std::string> runArgs = {"./a.out"};
            const ProcessOutcome runOut =
                runPosixProcess(sandbox.dir, runArgs, stdinFile, DEFAULT_TIMEOUT_MS, true);

            const bool runSuccess = runOut.started && !runOut.timedOut && runOut.exitCode == 0;

            std::string combinedStderr = compileOut.stderrStr;
            if (!runOut.stderrStr.empty())
            {
                if (!combinedStderr.empty() && combinedStderr.back() != '\n')
                    combinedStderr += '\n';
                combinedStderr += runOut.stderrStr;
            }
            if (runOut.timedOut)
            {
                if (!combinedStderr.empty() && combinedStderr.back() != '\n')
                    combinedStderr += '\n';
                combinedStderr += "Execution timed out after 2s";
            }

            nlohmann::json callStackJson;
            nlohmann::json watchVarsJson;
            populateDebugState(targetRel, activeContents[targetRel], true, runSuccess,
                               runOut.exitCode, callStackJson, watchVarsJson);

            res.ok = true;
            res.data = nlohmann::json{
                {"ok", true},
                {"linter_blocked", false},
                {"linter_violations", nlohmann::json::array()},
                {"circular_include", false},
                {"cycle_path", nlohmann::json::array()},
                {"compile_success", true},
                {"run_success", runSuccess},
                {"timed_out", runOut.timedOut},
                {"stdout", runOut.stdoutStr},
                {"stderr", combinedStderr},
                {"errors", errorsJson},
                {"call_stack", std::move(callStackJson)},
                {"watch_vars", std::move(watchVarsJson)}
            };
            return res;
#endif
        }
    };
} // namespace include::compiler
