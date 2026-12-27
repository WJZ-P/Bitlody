#include "api/commands/transcription/PianoModel.h"

#include "BitlodyAssets.h"
#include "api/commands/support/Paths.h"

#include <chrono>
#include <exception>
#include <memory>
#include <mutex>
#include <utility>

namespace bitlody::cmd::transcription {
namespace {

constexpr const char* kRegistration = "transcription.kongFile";
constexpr const char* kFile = "bytedance_fp32.onnx";
constexpr const char* kSha = "db9d83e1cc1bfc5dacd8ceea325150bb8dd83ace7674040e4cd2f3376c116144";
constexpr int kBytes = 154214207;

juce::File environmentFile(const char* key) {
    const auto path = juce::SystemStats::getEnvironmentVariable(key, {});
    return juce::File::isAbsolutePath(path) ? juce::File(path) : juce::File();
}

Json modelInfo(const Model& model) {
    return {{"id", kPiano}, {"file", kFile}, {"revision", "30f5e4a605cbd6ad01fd43df3dac7b61fba7488c"},
            {"source_page", "https://huggingface.co/felixliao617/piano-transcription-onnx"},
            {"bytes", kBytes}, {"sha256", kSha}, {"acquisition", "user_import_only"},
            {"license_status", model.approved ? "user_confirmed" : "review_required"},
            {"runtime_required", "Python with NumPy and ONNX Runtime CPU, configured via BITLODY_MODEL_PYTHON"},
            {"required_bytes", 0}, {"network", false}, {"project_changed", false}};
}

bool stopped(const CallPtr& call) { return call->cancelled || juce::Thread::currentThreadShouldExit(); }

void inspectModel(CommandContext& context, const Args& args, const MemoryPtr& memory, CommandDone done, bool importing) {
    Model model = localModel(context.session);
    if (importing) {
        if (!args.boolean("approved")) return done(makeError("license_required", "Confirm permission to use this specific local model before importing."));
        const auto file = readPath(args.text("file"), "file");
        if (!file) return done(file.error());
        model = {*file, true};
    }
    const auto call = currentCall();
    auto result = std::make_shared<Result<Json>>(makeError("model_error", "The model check did not finish."));
    memory->worker().run([model, call, result] {
        try { *result = pianoWorker(model, call); }
        catch (const std::exception&) { *result = makeError("model_error", "Could not verify the piano model."); }
    }, [model, result, call, importing, &session = context.session, done = std::move(done)] {
        if (call->cancelled) return done(cancelledError());
        if (!*result) return done(result->error());
        const auto& status = **result;
        if (importing) {
            if (status.at("status") != "ready") return done(modelError(status));
            session.settings().set(kRegistration, pathText(model.file));
        }
        done(success(status));
    });
}

}  // namespace

Model localModel(Session& session) {
    const auto saved = toJuce(session.settings().get<std::string>(kRegistration, {}));
    if (juce::File::isAbsolutePath(saved)) return {juce::File(saved), true};
    auto dir = environmentFile("BITLODY_MODEL_DIR");
    if (dir == juce::File() && session.options().settingsDir != juce::File())
        dir = session.options().settingsDir.getChildFile("Models");
    return {dir == juce::File() ? dir : dir.getChildFile(kFile), false};
}

Error modelError(const Json& info) {
    const auto status = info.value("status", "incompatible");
    return makeError(status == "missing" ? "model_missing" : status,
                     std::string(kPiano) + ": " + status + ". Run transcription_model for local requirements.",
                     info.value("next", "Use models=none to inspect the signal with no model."));
}

Result<Json> pianoWorker(const Model& model, const CallPtr& call, const std::vector<float>& samples) {
    Json result = modelInfo(model);
    const auto status = [&](const std::string& code, const std::string& next) {
        result["status"] = code;
        result["next"] = next;
        return result;
    };
    if (stopped(call)) return cancelledError();
    if (!model.file.existsAsFile()) {
        result["required_bytes"] = kBytes;
        return status("missing", "Provide an approved local file to transcription_import or use models=none.");
    }
    if (model.file.getSize() != kBytes) return status("digest_mismatch", "Wrong byte count. Choose the exact reviewed revision.");
    if (!model.approved) return status("license_required", "Review the terms and use transcription_import with your approved file.");
    const auto python = environmentFile("BITLODY_MODEL_PYTHON");
    if (!python.existsAsFile()) return status("runtime_missing", "Set BITLODY_MODEL_PYTHON to an approved Python executable with numpy and onnxruntime.");

    // One inference session at a time also limits peak memory for concurrent MCP requests.
    static std::mutex mutex;
    const std::unique_lock lock(mutex, std::try_to_lock);
    if (!lock.owns_lock()) return status("busy", "Wait for the other piano model operation to finish.");
    juce::TemporaryFile script(".py"), input(".f32"), output(".json");
    if (!script.getFile().replaceWithData(bitlody_assets::kong_py, bitlody_assets::kong_pySize))
        return makeError("write_failed", "No temporary space for the offline adapter.");
    juce::StringArray command{python.getFullPathName(), "-I", "-B", script.getFile().getFullPathName(),
                              model.file.getFullPathName(), kSha, output.getFile().getFullPathName()};
    if (!samples.empty()) {
        if (!input.getFile().replaceWithData(samples.data(), samples.size() * sizeof(float)))
            return makeError("write_failed", "No temporary space for the selected audio.");
        command.add(input.getFile().getFullPathName());
    }
    juce::ChildProcess process;
    if (!process.start(command, 0)) return status("runtime_missing", "Check BITLODY_MODEL_PYTHON.");
    const auto timeout = std::chrono::steady_clock::now() + std::chrono::minutes(5);
    while (!process.waitForProcessToFinish(100)) {
        if (!stopped(call) && std::chrono::steady_clock::now() < timeout) continue;
        process.kill();
        process.waitForProcessToFinish(1000);
        return stopped(call) ? cancelledError() : makeError("timeout", "The local piano worker exceeded five minutes.");
    }
    if (stopped(call)) return cancelledError();
    if (process.getExitCode() != 0 || output.getFile().getSize() > 4 * 1024 * 1024)
        return status("model_error", "The piano worker exited unexpectedly. Check memory and runtime versions.");
    const auto reply = Json::parse(fromJuce(output.getFile().loadFileAsString()), nullptr, false);
    if (!reply.is_object() || !reply.contains("status") || !reply["status"].is_string())
        return status("model_error", "The piano worker did not return a valid result.");
    if (reply.at("status") != "ready")
        return status(reply.at("status").get<std::string>(), "Check the exact revision, CPU provider and Python runtime.");
    result.update(reply);
    return result;
}

void addModelCommands(CommandRegistry& registry, const MemoryPtr& memory) {
    for (const bool importing : {false, true}) {
        Command c;
        c.name = importing ? "transcription_import" : "transcription_model";
        c.title = importing ? "Register a local piano model" : "Check local transcription model";
        c.titleZh = importing ? "登记本地钢琴模型" : "检查本地扒谱模型";
        c.kind = importing ? CommandKind::file : CommandKind::query;
        c.description = importing ? "Register the user's approved local Kong piano ONNX by reference after digest, CPU and tensor checks. Never downloads or copies weights. Requires explicit user permission."
                                  : "List local requirements and check the optional Kong piano model and CPU runtime. Never downloads anything.";
        c.advanced = true;
        c.params = {optional("model", schema::oneOf({kPiano}, "The supported offline adapter"))};
        if (importing) {
            c.params.push_back(required("file", schema::text("Absolute path to the local model")));
            c.params.push_back(required("approved", schema::boolean("Only true after the user has confirmed authorization to use the file")));
        } else c.params.push_back(optional("op", schema::oneOf({"list", "check"}, "List and check the pinned model")));
        c.runAsync = [memory, importing](CommandContext& context, const Args& args, CommandDone done) {
            inspectModel(context, args, memory, std::move(done), importing);
        };
        registry.add(std::move(c));
    }
}

}  // namespace bitlody::cmd::transcription
