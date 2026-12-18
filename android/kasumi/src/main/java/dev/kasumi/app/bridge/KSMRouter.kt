package dev.kasumi.app.bridge

import dev.kasumi.app.generated.KSMGeneratedContract
import dev.kasumi.app.internal.KSMVersionMetadata
import org.json.JSONArray
import org.json.JSONException
import org.json.JSONObject
import java.util.Locale
import java.util.concurrent.ConcurrentHashMap

class KSMRouter(
    private val fileSystem: KSMFileSystem? = null,
    private val hostServices: KSMHostServices? = null,
    allowedCommands: Collection<String> = emptyList(),
    allowedPermissions: Collection<String> = emptyList(),
    private val eventSender: (String) -> Unit = {},
    plugins: Collection<KSMPlugin> = emptyList(),
    private val frameworkPlugins: Collection<String> = emptyList(),
    requiredAppPlugins: Collection<String> = emptyList(),
    private val requestScope: String = "",
    private val eventBroadcaster:
        ((String, JSONObject) -> Boolean)? = null
) {
    companion object {
        private const val MAX_INLINE_TEXT_BYTES = 64 * 1024
    }

    private val frameworkRegistry = KSMAppPluginRegistry(
        enabledFrameworkPlugins(frameworkPlugins)
    )
    private val appPluginRegistry = KSMAppPluginRegistry(plugins)

    init {
        for (plugin in plugins) {
            require(
                plugin.id !in KSMGeneratedContract.plugins &&
                    plugin.id != "capabilities"
            ) {
                "The application plugin ID conflicts with a framework plugin."
            }
            require(
                plugin.commands.none { it in KSMGeneratedContract.commands }
            ) {
                "An application plugin cannot own a framework command."
            }
            require(
                plugin.events.none { it in KSMGeneratedContract.events }
            ) {
                "An application plugin cannot own a framework event."
            }
        }
        val missing = requiredAppPlugins.filter {
            it !in appPluginRegistry.ids
        }
        require(missing.isEmpty()) {
            "Application plugin implementations are missing: " +
                missing.joinToString(", ")
        }
    }

    private val subscribedEvents = ConcurrentHashMap.newKeySet<String>()
    private val allowedCommandNames = allowedCommands.toSet()
    private val generatedCommands: List<String> =
        KSMCommandRegistry.supportedCommands.filter {
            it in allowedCommandNames
        }
    private val knownPermissions = (
        KSMCommandRegistry.permissions +
            frameworkRegistry.permissions +
            appPluginRegistry.permissions
    ).toSet()
    private val grantedPermissions = ConcurrentHashMap.newKeySet<String>().apply {
        addAll(allowedPermissions.filter { it in knownPermissions })
    }
    private val pluginCommands = (
        frameworkRegistry.commands + appPluginRegistry.commands
    ).filter { command ->
        (
            !KSMGeneratedContract.isKnownCommand(command) ||
                command in KSMCommandRegistry.supportedCommands
            ) &&
            command in allowedCommandNames
    }
    val supportedCommands: List<String> = (
        generatedCommands + pluginCommands
    ).distinct()
    val grantedPermissionNames: List<String> = grantedPermissions.sorted()
    internal val capabilityCommands: List<String> =
        supportedCommands.filter { command ->
            val required = if (KSMGeneratedContract.isKnownCommand(command)) {
                KSMGeneratedContract.commandPermissions[command].orEmpty()
            } else {
                appPluginRegistry.permissionsForCommand(command)
            }
            required.all { permission -> permission in grantedPermissions }
        }
    val supportedPlugins: List<String> = frameworkPluginIds()

    init {
        frameworkRegistry.start(
            KSMPluginContext(
                fileSystem = fileSystem,
                hostServices = hostServices,
                hasPermission = { permission ->
                    permission in grantedPermissions
                },
                windowId = requestScope.ifEmpty { null },
                emitEvent = { event, payload ->
                    emitEvent(event, payload)
                }
            )
        )
        appPluginRegistry.start(
            KSMPluginContext(
                fileSystem = fileSystem,
                hostServices = hostServices,
                hasPermission = { permission ->
                    permission in grantedPermissions
                },
                windowId = requestScope.ifEmpty { null },
                emitEvent = { event, payload ->
                    emitEvent(event, payload)
                }
            )
        )
    }

    fun emitEvent(event: String, payload: JSONObject): Boolean {
        appPluginRegistry.notifyFrameworkEvent(event, payload)
        if (event !in subscribedEvents) {
            return false
        }
        eventSender(
            JSONObject()
                .put("type", "event")
                .put("event", event)
                .put("payload", payload)
                .toString()
        )
        return true
    }

    fun emitSystemEvent(event: String, payload: JSONObject) {
        appPluginRegistry.notifyFrameworkEvent(event, payload)
        eventSender(
            JSONObject()
                .put("type", "event")
                .put("event", event)
                .put("payload", payload)
                .toString()
        )
    }

    fun close() {
        appPluginRegistry.stop()
        frameworkRegistry.stop()
    }

    fun handleMessage(message: String): String {
        if (message.toByteArray(Charsets.UTF_8).size > 64 * 1024) {
            return errorResponse(
                JSONObject.NULL,
                "INVALID_ARGS",
                "Request exceeds the 64KB message limit."
            )
        }
        var responseId: Any? = JSONObject.NULL
        return try {
            val request = JSONObject(message)
            if (request.optString("type") == "cancel") {
                return ""
            }
            val id = request.opt("id")
            responseId = id
            if (
                request.optString("type") != "request" ||
                !request.has("id") ||
                request.opt("id") !is String ||
                !request.has("cmd") ||
                request.opt("cmd") !is String ||
                !request.opt("args").isJsonObject()
            ) {
                errorResponse(id, "INVALID_ARGS", "Request fields are invalid.")
            } else {
                val args = request.getJSONObject("args")
                val command = request.getString("cmd")
                val generatedCommand = KSMGeneratedContract.isKnownCommand(command)
                val frameworkCommand = frameworkRegistry.owns(command)
                val appCommand = appPluginRegistry.owns(command)
                if (!generatedCommand && !frameworkCommand && !appCommand) {
                    return errorResponse(
                        id,
                        "UNKNOWN_COMMAND",
                        "The command is not registered."
                    )
                }
                if (command !in supportedCommands) {
                    val supportedOnPlatform = when {
                        generatedCommand ->
                            command in KSMCommandRegistry.supportedCommands
                        frameworkCommand || appCommand -> true
                        else -> false
                    }
                    return errorResponse(
                        id,
                        "NOT_SUPPORTED",
                        if (supportedOnPlatform) {
                            "The command is disabled by application configuration."
                        } else {
                            "The command is not supported on this platform."
                        }
                    )
                }
                val validArgs = if (frameworkCommand) {
                    frameworkRegistry.validateArgs(command, args)
                } else if (appCommand) {
                    appPluginRegistry.validateArgs(command, args)
                } else if (generatedCommand) {
                    KSMGeneratedContract.validateArgs(command, args)
                } else {
                    false
                }
                if (!validArgs) {
                    return errorResponse(
                        id,
                        "INVALID_ARGS",
                        "Arguments do not match the command schema."
                    )
                }
                if (frameworkCommand || appCommand) {
                    val rawRequestId = id as? String
                    val scopedRequestId = rawRequestId
                        ?.takeIf { requestScope.isNotEmpty() }
                        ?.let { "$requestScope:$it" }
                        ?: rawRequestId
                    val registry = if (frameworkCommand) {
                        frameworkRegistry
                    } else {
                        appPluginRegistry
                    }
                    val data = registry.handle(
                        command,
                        args,
                        KSMPluginContext(
                            fileSystem = fileSystem,
                            hostServices = hostServices,
                            hasPermission = { permission ->
                                permission in grantedPermissions
                            },
                            requestId = scopedRequestId,
                            windowId = requestScope.ifEmpty { null },
                            cancelToken = {
                                scopedRequestId?.let {
                                    hostServices?.isRequestCancelled(it)
                                } ?: false
                            },
                            emitEvent = { event, payload ->
                                eventBroadcaster?.invoke(event, payload)
                                    ?: emitEvent(event, payload)
                            }
                        )
                    ) ?: return errorResponse(
                        id,
                        "NOT_SUPPORTED",
                        "The command is not implemented on this host."
                    )
                    successResponse(id, data)
                } else when (command) {
                    "ping" -> successResponse(id, JSONObject().put("pong", true))
                    "capabilities.query" -> successResponse(
                        id,
                        JSONObject()
                            .put("platform", "android")
                            .put("commands", JSONArray(capabilityCommands))
                            .put("permissions", JSONArray(grantedPermissions.toList()))
                            .put("appId", hostServices?.appId() ?: "")
                            .put("plugins", capabilityPluginObjects())
                            .put(
                                "frameworkPlugins",
                                capabilityPluginObjects()
                            )
                            .put("appPlugins", appPluginObjects())
                    )
                    "app.getInfo" -> successResponse(
                        id,
                        JSONObject()
                            .put("name", "Kasumi")
                            .put(
                                "version",
                                hostServices?.appVersion()
                                    ?: KSMVersionMetadata.VERSION
                            )
                            .put("platform", "android")
                            .put(
                                "language",
                                hostServices?.language()
                                    ?: Locale.getDefault().toLanguageTag()
                            )
                    )
                    "permission.request" -> {
                        if (
                            args.opt("permission") !is String ||
                            args.getString("permission").isEmpty()
                        ) {
                            errorResponse(id, "INVALID_ARGS", "permission is required.")
                        } else {
                            val permission = args.getString("permission")
                            val known =
                                permission in KSMGeneratedContract.permissions ||
                                frameworkRegistry.knows(permission) ||
                                appPluginRegistry.knows(permission)
                            if (!known) {
                                return errorResponse(
                                    id,
                                    "INVALID_ARGS",
                                    "permission is not registered."
                                )
                            }
                            val granted = permission in grantedPermissions &&
                                (hostServices?.requestPermission(permission) ?: true)
                            successResponse(id, JSONObject().put("granted", granted))
                        }
                    }
                    "app.singleInstance.state" -> successResponse(
                        id,
                        JSONObject().put(
                            "primary",
                            hostServices?.isPrimaryInstance() ?: true
                        )
                    )
                    "app.singleInstance.focus" -> successResponse(
                        id,
                        JSONObject().put(
                            "focused",
                            hostServices?.focusMainWindow() ?: false
                        )
                    )
                    "tray.show", "tray.hide", "globalShortcut.register",
                    "globalShortcut.unregister" -> errorResponse(
                        id,
                        "NOT_SUPPORTED",
                        "The command is not supported on this platform."
                    )
                    "updater.check" -> {
                        val result = hostServices?.checkUpdate()
                            ?: KSMUpdateCheckResult()
                        successResponse(
                            id,
                            JSONObject()
                                .put("available", result.available)
                                .put("version", result.version ?: JSONObject.NULL)
                        )
                    }
                    "updater.download" -> {
                        val version = args.opt("version")
                        if (version !is String || version.isEmpty()) {
                            errorResponse(
                                id,
                                "INVALID_ARGS",
                                "version is required."
                            )
                        } else {
                            successResponse(
                                id,
                                JSONObject().put(
                                    "downloaded",
                                    hostServices?.downloadUpdate(version) ?: false
                                )
                            )
                        }
                    }
                    "event.subscribe" -> {
                        val event = args.opt("event")
                        if (event !is String || event.isEmpty()) {
                            errorResponse(id, "INVALID_ARGS", "event is required.")
                        } else if (
                            event !in KSMGeneratedContract.events &&
                            !frameworkRegistry.knowsEvent(event) &&
                            !appPluginRegistry.knowsEvent(event)
                        ) {
                            errorResponse(id, "INVALID_ARGS", "event is not registered.")
                        } else {
                            subscribedEvents.add(event)
                            successResponse(id, JSONObject().put("subscribed", true))
                        }
                    }
                    "event.unsubscribe" -> {
                        val event = args.opt("event")
                        if (event !is String || event.isEmpty()) {
                            errorResponse(id, "INVALID_ARGS", "event is required.")
                        } else if (
                            event !in KSMGeneratedContract.events &&
                            !frameworkRegistry.knowsEvent(event) &&
                            !appPluginRegistry.knowsEvent(event)
                        ) {
                            errorResponse(id, "INVALID_ARGS", "event is not registered.")
                        } else {
                            subscribedEvents.remove(event)
                            successResponse(id, JSONObject().put("unsubscribed", true))
                        }
                    }
                    "fs.readText" -> readText(id, args)
                    "fs.writeText" -> writeText(id, args)
                    "fs.exists" -> exists(id, args)
                    "fs.remove" -> remove(id, args)
                    "fs.readDir" -> readDir(id, args)
                    "fs.mkdir" -> makeDirectory(id, args)
                    "fs.stat" -> stat(id, args)
                    "dialog.message", "dialog.confirm" -> showDialog(
                        id,
                        command,
                        args
                    )
                    "dialog.openFile" -> openFile(id, args)
                    "dialog.saveFile" -> saveFile(id, args)
                    "clipboard.readText" -> readClipboard(id)
                    "clipboard.writeText" -> writeClipboard(id, args)
                    "notification.show" -> showNotification(id, args)
                    "device.getInfo" -> deviceInfo(id)
                    "shell.openExternal" -> openExternal(id, args)
                    "http.download" -> download(id, args)
                    "sql.drivers" -> sqlDrivers(id)
                    "sql.open" -> sqlOpen(id, args)
                    "sql.query" -> sqlQuery(id, args)
                    "sql.execute" -> sqlExecute(id, args)
                    "sql.close" -> sqlClose(id, args)
                    "window.setTitle",
                    "window.minimize",
                    "window.maximize",
                    "window.setSize" -> errorResponse(
                        id,
                        "NOT_SUPPORTED",
                        "The command is not supported on this platform."
                    )
                    "window.close" -> {
                        if (!requirePermission(id, "window.control")) {
                            return errorResponse(
                                id,
                                "PERMISSION_DENIED",
                                "The requested permission was denied."
                            )
                        }
                        val host = hostServices ?: return errorResponse(
                            id,
                            "NOT_SUPPORTED",
                            "The window service is not configured."
                        )
                        successResponse(
                            id,
                            JSONObject().put("closed", host.closeWindow())
                        )
                    }
                    "app.exit" -> {
                        if (!requirePermission(id, "window.control")) {
                            return errorResponse(
                                id,
                                "PERMISSION_DENIED",
                                "The requested permission was denied."
                            )
                        }
                        val host = hostServices ?: return errorResponse(
                            id,
                            "NOT_SUPPORTED",
                            "The application service is not configured."
                        )
                        successResponse(
                            id,
                            JSONObject().put("exited", host.exitApp())
                        )
                    }
                    else -> errorResponse(
                        id,
                        "NOT_SUPPORTED",
                        "The command is registered but not implemented on this host."
                    )
                }
            }
        } catch (_: JSONException) {
            errorResponse(JSONObject.NULL, "INVALID_ARGS", "Request is not valid JSON.")
        } catch (error: KSMHostException) {
            errorResponse(responseId, error.code, error.message)
        } catch (_: Exception) {
            errorResponse(JSONObject.NULL, "INTERNAL_ERROR", "The command failed unexpectedly.")
        }
    }

    private fun readText(id: Any?, args: JSONObject): String {
        if (!requirePermission(id, "fs.read")) {
            return errorResponse(id, "PERMISSION_DENIED", "The requested permission was denied.")
        }
        val path = args.opt("path")
        if (path !is String || path.isEmpty()) {
            return errorResponse(id, "INVALID_ARGS", "path is required.")
        }
        if (!KSMVirtualPath.isSafe(path)) {
            return errorResponse(id, "PERMISSION_DENIED", "The path is outside the sandbox.")
        }
        val isReadOnly = KSMVirtualPath.isReadOnly(path)
        val isPicked = KSMVirtualPath.isPicked(path)
        if ((isReadOnly || isPicked) && hostServices == null) {
            return errorResponse(
                id,
                "NOT_SUPPORTED",
                if (isReadOnly) {
                    "The bundled file service is not configured."
                } else {
                    "The picked file service is not configured."
                }
            )
        }
        val fs = fileSystem
        if (!isReadOnly && fs == null) {
            return errorResponse(
                id,
                "NOT_SUPPORTED",
                "The filesystem is not configured."
            )
        }
        val value = when {
            isReadOnly -> hostServices?.readBundledText(path)
            isPicked -> hostServices?.readPickedText(path)
            else -> fs?.readText(path)
        }
        if (value == null) {
            val exists = when {
                isReadOnly -> hostServices?.bundledExists(path) == true
                isPicked -> hostServices?.pickedExists(path) == true
                else -> fs?.exists(path) == true
            }
            return if (exists) {
                errorResponse(id, "IO_ERROR", "The file could not be read.")
            } else {
                errorResponse(id, "NOT_FOUND", "The file was not found.")
            }
        }
        return textResponse(id, value, path)
    }

    private fun writeText(id: Any?, args: JSONObject): String {
        if (!requirePermission(id, "fs.write")) {
            return errorResponse(id, "PERMISSION_DENIED", "The requested permission was denied.")
        }
        val path = args.opt("path")
        val content = args.opt("content")
        if (path !is String || path.isEmpty() || content !is String) {
            return errorResponse(id, "INVALID_ARGS", "path and content are required.")
        }
        if (!KSMVirtualPath.isSafe(path)) {
            return errorResponse(id, "PERMISSION_DENIED", "The path is outside the sandbox.")
        }
        if (KSMVirtualPath.isReadOnly(path)) {
            return errorResponse(id, "PERMISSION_DENIED", "The path is read-only.")
        }
        val fs = fileSystem ?: return errorResponse(
            id,
            "NOT_SUPPORTED",
            "The filesystem is not configured."
        )
        val isPicked = KSMVirtualPath.isPicked(path)
        if (isPicked && hostServices == null) {
            return errorResponse(
                id,
                "NOT_SUPPORTED",
                "The picked file service is not configured."
            )
        }
        val written = if (isPicked) {
            hostServices?.writePickedText(path, content) == true
        } else {
            fs.writeText(path, content)
        }
        if (!written) {
            return errorResponse(id, "IO_ERROR", "The file could not be written.")
        }
        return successResponse(id, JSONObject().put("written", true))
    }

    private fun exists(id: Any?, args: JSONObject): String {
        if (!requirePermission(id, "fs.read")) {
            return errorResponse(id, "PERMISSION_DENIED", "The requested permission was denied.")
        }
        val path = args.opt("path")
        if (path !is String || path.isEmpty()) {
            return errorResponse(id, "INVALID_ARGS", "path is required.")
        }
        if (!KSMVirtualPath.isSafe(path)) {
            return errorResponse(id, "PERMISSION_DENIED", "The path is outside the sandbox.")
        }
        val isReadOnly = KSMVirtualPath.isReadOnly(path)
        val isPicked = KSMVirtualPath.isPicked(path)
        if ((isReadOnly || isPicked) && hostServices == null) {
            return errorResponse(
                id,
                "NOT_SUPPORTED",
                if (isReadOnly) {
                    "The bundled file service is not configured."
                } else {
                    "The picked file service is not configured."
                }
            )
        }
        val fs = fileSystem
        if (!isReadOnly && fs == null) {
            return errorResponse(
                id,
                "NOT_SUPPORTED",
                "The filesystem is not configured."
            )
        }
        val exists = when {
            isReadOnly -> hostServices?.bundledExists(path) == true
            isPicked -> hostServices?.pickedExists(path) == true
            else -> fs?.exists(path) == true
        }
        return successResponse(id, JSONObject().put("exists", exists))
    }

    private fun remove(id: Any?, args: JSONObject): String {
        if (!requirePermission(id, "fs.remove")) {
            return errorResponse(id, "PERMISSION_DENIED", "The requested permission was denied.")
        }
        val path = args.opt("path")
        if (path !is String || path.isEmpty()) {
            return errorResponse(id, "INVALID_ARGS", "path is required.")
        }
        if (!KSMVirtualPath.isSafe(path)) {
            return errorResponse(id, "PERMISSION_DENIED", "The path is outside the sandbox.")
        }
        if (KSMVirtualPath.isReadOnly(path)) {
            return errorResponse(id, "PERMISSION_DENIED", "The path is read-only.")
        }
        val fs = fileSystem ?: return errorResponse(
            id,
            "NOT_SUPPORTED",
            "The filesystem is not configured."
        )
        val isPicked = KSMVirtualPath.isPicked(path)
        if (isPicked && hostServices == null) {
            return errorResponse(
                id,
                "NOT_SUPPORTED",
                "The picked file service is not configured."
            )
        }
        val removed = if (isPicked) {
            hostServices?.removePicked(path) == true
        } else {
            fs.remove(path)
        }
        return successResponse(id, JSONObject().put("removed", removed))
    }

    private fun readDir(id: Any?, args: JSONObject): String {
        if (!requirePermission(id, "fs.read")) {
            return errorResponse(id, "PERMISSION_DENIED", "The requested permission was denied.")
        }
        val path = args.opt("path")
        if (path !is String || path.isEmpty()) {
            return errorResponse(id, "INVALID_ARGS", "path is required.")
        }
        if (!KSMVirtualPath.isSafeDirectory(path) || KSMVirtualPath.isPicked(path)) {
            return errorResponse(
                id,
                "PERMISSION_DENIED",
                "The path is not a readable directory."
            )
        }
        if (KSMVirtualPath.isReadOnly(path) && hostServices == null) {
            return errorResponse(
                id,
                "NOT_SUPPORTED",
                "The bundled file service is not configured."
            )
        }
        if (!KSMVirtualPath.isReadOnly(path) && fileSystem == null) {
            return errorResponse(
                id,
                "NOT_SUPPORTED",
                "The filesystem is not configured."
            )
        }
        val entries = when {
            KSMVirtualPath.isReadOnly(path) -> hostServices?.readBundledDirectory(path)
            else -> fileSystem?.readDir(path)
        }
        if (entries == null) {
            val metadata = when {
                KSMVirtualPath.isReadOnly(path) -> hostServices?.bundledStat(path)
                else -> fileSystem?.stat(path)
            }
            return when {
                metadata != null && metadata.kind != KSMFileKind.DIRECTORY ->
                    errorResponse(id, "INVALID_ARGS", "The path is not a directory.")
                metadata != null ->
                    errorResponse(id, "IO_ERROR", "The directory could not be read.")
                else -> errorResponse(id, "NOT_FOUND", "The directory was not found.")
            }
        }
        val values = JSONArray()
        for (entry in entries) {
            values.put(
                JSONObject()
                    .put("name", entry.name)
                    .put("path", entry.path)
                    .put("kind", fileKindName(entry.kind))
                    .put("size", entry.size)
                    .put("modifiedAt", entry.modifiedAt ?: JSONObject.NULL)
            )
        }
        return successResponse(id, JSONObject().put("entries", values))
    }

    private fun makeDirectory(id: Any?, args: JSONObject): String {
        if (!requirePermission(id, "fs.write")) {
            return errorResponse(id, "PERMISSION_DENIED", "The requested permission was denied.")
        }
        val path = args.opt("path")
        if (path !is String || path.isEmpty()) {
            return errorResponse(id, "INVALID_ARGS", "path is required.")
        }
        if (
            !KSMVirtualPath.isSafeDirectory(path) ||
            KSMVirtualPath.isReadOnly(path) ||
            KSMVirtualPath.isPicked(path)
        ) {
            return errorResponse(
                id,
                "PERMISSION_DENIED",
                "The path is outside the writable sandbox."
            )
        }
        if (args.has("recursive") && args.opt("recursive") !is Boolean) {
            return errorResponse(id, "INVALID_ARGS", "recursive must be a boolean.")
        }
        val recursive = args.optBoolean("recursive", false)
        val fs = fileSystem ?: return errorResponse(
            id,
            "NOT_SUPPORTED",
            "The filesystem is not configured."
        )
        val created = fs.makeDirectory(path, recursive) ?: return errorResponse(
            id,
            "IO_ERROR",
            "The directory could not be created."
        )
        return successResponse(id, JSONObject().put("created", created))
    }

    private fun stat(id: Any?, args: JSONObject): String {
        if (!requirePermission(id, "fs.read")) {
            return errorResponse(id, "PERMISSION_DENIED", "The requested permission was denied.")
        }
        val path = args.opt("path")
        if (path !is String || path.isEmpty()) {
            return errorResponse(id, "INVALID_ARGS", "path is required.")
        }
        if (!KSMVirtualPath.isSafeStat(path) || path == "app://picked") {
            return errorResponse(id, "PERMISSION_DENIED", "The path is outside the sandbox.")
        }
        if (
            (KSMVirtualPath.isPicked(path) || KSMVirtualPath.isReadOnly(path)) &&
            hostServices == null
        ) {
            return errorResponse(
                id,
                "NOT_SUPPORTED",
                if (KSMVirtualPath.isPicked(path)) {
                    "The picked file service is not configured."
                } else {
                    "The bundled file service is not configured."
                }
            )
        }
        if (
            !KSMVirtualPath.isPicked(path) &&
            !KSMVirtualPath.isReadOnly(path) &&
            fileSystem == null
        ) {
            return errorResponse(
                id,
                "NOT_SUPPORTED",
                "The filesystem is not configured."
            )
        }
        val metadata = when {
            KSMVirtualPath.isPicked(path) -> hostServices?.pickedStat(path)
            KSMVirtualPath.isReadOnly(path) -> hostServices?.bundledStat(path)
            else -> fileSystem?.stat(path)
        } ?: return errorResponse(id, "NOT_FOUND", "The path was not found.")
        return successResponse(id, metadataJson(metadata))
    }

    private fun metadataJson(metadata: KSMFileMetadata): JSONObject {
        return JSONObject()
            .put("kind", fileKindName(metadata.kind))
            .put("size", metadata.size)
            .put("modifiedAt", metadata.modifiedAt ?: JSONObject.NULL)
    }

    private fun fileKindName(kind: KSMFileKind): String {
        return if (kind == KSMFileKind.DIRECTORY) "directory" else "file"
    }

    private fun showDialog(id: Any?, command: String, args: JSONObject): String {
        if (!requirePermission(id, "dialog")) {
            return errorResponse(id, "PERMISSION_DENIED", "The requested permission was denied.")
        }
        val host = hostServices ?: return errorResponse(
            id,
            "NOT_SUPPORTED",
            "The dialog service is not configured."
        )
        val title = args.opt("title")
        val message = args.opt("message")
        if (title !is String || message !is String) {
            return errorResponse(id, "INVALID_ARGS", "title and message are required.")
        }
        val confirmed = if (command == "dialog.message") {
            host.showMessage(title, message)
        } else {
            host.confirm(title, message)
        }
        return successResponse(id, JSONObject().put("confirmed", confirmed))
    }

    private fun openFile(id: Any?, args: JSONObject): String {
        if (!requirePermission(id, "dialog")) {
            return errorResponse(id, "PERMISSION_DENIED", "The requested permission was denied.")
        }
        val host = hostServices ?: return errorResponse(
            id,
            "NOT_SUPPORTED",
            "The dialog service is not configured."
        )
        val filters = mutableListOf<String>()
        if (args.has("filters")) {
            val raw = args.optJSONArray("filters")
                ?: return errorResponse(id, "INVALID_ARGS", "filters must be an array.")
            for (index in 0 until raw.length()) {
                val filter = raw.opt(index)
                if (filter !is String) {
                    return errorResponse(
                        id,
                        "INVALID_ARGS",
                        "filters must contain strings."
                    )
                }
                filters.add(filter)
            }
        }
        val file = host.openFile(filters)
        return successResponse(
            id,
            JSONObject().put("file", file ?: JSONObject.NULL)
        )
    }

    private fun saveFile(id: Any?, args: JSONObject): String {
        if (!requirePermission(id, "dialog")) {
            return errorResponse(id, "PERMISSION_DENIED", "The requested permission was denied.")
        }
        val host = hostServices ?: return errorResponse(
            id,
            "NOT_SUPPORTED",
            "The dialog service is not configured."
        )
        val suggested = if (args.has("suggestedName") && !args.isNull("suggestedName")) {
            args.opt("suggestedName")
        } else {
            null
        }
        if (suggested != null && suggested !is String) {
            return errorResponse(
                id,
                "INVALID_ARGS",
                "suggestedName must be a string."
            )
        }
        val file = host.saveFile(suggested ?: "")
        return successResponse(
            id,
            JSONObject().put("file", file ?: JSONObject.NULL)
        )
    }

    private fun readClipboard(id: Any?): String {
        if (!requirePermission(id, "clipboard.read")) {
            return errorResponse(id, "PERMISSION_DENIED", "The requested permission was denied.")
        }
        val host = hostServices ?: return errorResponse(
            id,
            "NOT_SUPPORTED",
            "The clipboard service is not configured."
        )
        return successResponse(
            id,
            JSONObject().put("text", host.readClipboardText() ?: "")
        )
    }

    private fun writeClipboard(id: Any?, args: JSONObject): String {
        if (!requirePermission(id, "clipboard.write")) {
            return errorResponse(id, "PERMISSION_DENIED", "The requested permission was denied.")
        }
        val host = hostServices ?: return errorResponse(
            id,
            "NOT_SUPPORTED",
            "The clipboard service is not configured."
        )
        val text = args.opt("text")
        if (text !is String) {
            return errorResponse(id, "INVALID_ARGS", "text is required.")
        }
        return successResponse(
            id,
            JSONObject().put("written", host.writeClipboardText(text))
        )
    }

    private fun showNotification(id: Any?, args: JSONObject): String {
        if (!requirePermission(id, "notification.show")) {
            return errorResponse(id, "PERMISSION_DENIED", "The requested permission was denied.")
        }
        val host = hostServices ?: return errorResponse(
            id,
            "NOT_SUPPORTED",
            "The notification service is not configured."
        )
        if (!host.hasRuntimePermission("notification.show")) {
            return errorResponse(
                id,
                "PERMISSION_DENIED",
                "The requested permission was denied."
            )
        }
        val title = args.opt("title")
        val body = args.opt("body")
        if (title !is String || body !is String) {
            return errorResponse(id, "INVALID_ARGS", "title and body are required.")
        }
        return successResponse(
            id,
            JSONObject().put("shown", host.showNotification(title, body))
        )
    }

    private fun deviceInfo(id: Any?): String {
        if (!requirePermission(id, "device.info")) {
            return errorResponse(id, "PERMISSION_DENIED", "The requested permission was denied.")
        }
        val host = hostServices ?: return errorResponse(
            id,
            "NOT_SUPPORTED",
            "The device service is not configured."
        )
        val info = host.deviceInfo() ?: return errorResponse(
            id,
            "NOT_SUPPORTED",
            "The device service is not configured."
        )
        return successResponse(
            id,
            JSONObject()
                .put("platform", info.platform)
                .put("osVersion", info.osVersion)
                .put("model", info.model)
                .put("manufacturer", info.manufacturer)
                .put("appVersion", info.appVersion)
                .put("language", info.language)
                .put("screenWidth", info.screenWidth)
                .put("screenHeight", info.screenHeight)
                .put("density", info.density)
                .put("deviceName", info.deviceName)
                .put("timezone", info.timezone)
                .put("architecture", info.architecture)
        )
    }

    private fun openExternal(id: Any?, args: JSONObject): String {
        if (!requirePermission(id, "shell.open")) {
            return errorResponse(id, "PERMISSION_DENIED", "The requested permission was denied.")
        }
        val host = hostServices ?: return errorResponse(
            id,
            "NOT_SUPPORTED",
            "The shell service is not configured."
        )
        val url = args.opt("url")
        if (url !is String || url.isEmpty()) {
            return errorResponse(id, "INVALID_ARGS", "url is required.")
        }
        if (KSMHttpPolicy.parseHttpUrl(url) == null) {
            return errorResponse(id, "INVALID_ARGS", "url must be an absolute HTTP or HTTPS URL.")
        }
        if (!host.isExternalUrlAllowed(url)) {
            return errorResponse(id, "PERMISSION_DENIED", "The URL origin is not allowlisted.")
        }
        return successResponse(id, JSONObject().put("opened", host.openExternal(url)))
    }

    private fun download(id: Any?, args: JSONObject): String {
        if (!requirePermission(id, "http.download")) {
            return errorResponse(id, "PERMISSION_DENIED", "The requested permission was denied.")
        }
        val host = hostServices ?: return errorResponse(
            id,
            "NOT_SUPPORTED",
            "The download service is not configured."
        )
        val url = args.opt("url")
        val path = args.opt("path")
        if (url !is String || url.isEmpty() || path !is String || path.isEmpty()) {
            return errorResponse(id, "INVALID_ARGS", "url and path are required.")
        }
        if (KSMHttpPolicy.parseHttpUrl(url, httpsOnly = true) == null) {
            return errorResponse(id, "INVALID_ARGS", "url must use HTTPS.")
        }
        if (
            !KSMVirtualPath.isSafe(path) ||
            KSMVirtualPath.isReadOnly(path) ||
            KSMVirtualPath.isPicked(path)
        ) {
            return errorResponse(id, "PERMISSION_DENIED", "path is outside the writable sandbox.")
        }
        if (args.has("overwrite") && args.opt("overwrite") !is Boolean) {
            return errorResponse(id, "INVALID_ARGS", "overwrite must be a boolean.")
        }
        val overwrite = args.optBoolean("overwrite", false)
        val result = try {
            host.download(url, path, overwrite, id as? String)
        } catch (error: KSMHostException) {
            return errorResponse(id, error.code, error.message)
        } ?: return errorResponse(
            id,
            "IO_ERROR",
            "The download could not be completed."
        )
        return successResponse(
            id,
            JSONObject()
                .put("path", result.path)
                .put("bytes", result.bytes)
        )
    }

    private fun sqlDrivers(id: Any?): String {
        if (!requirePermission(id, "sql")) {
            return errorResponse(id, "PERMISSION_DENIED", "The requested permission was denied.")
        }
        val host = hostServices ?: return errorResponse(
            id,
            "NOT_SUPPORTED",
            "The SQL service is not configured."
        )
        return successResponse(
            id,
            JSONObject().put("drivers", JSONArray(host.sqlDrivers()))
        )
    }

    private fun sqlOpen(id: Any?, args: JSONObject): String {
        if (!requirePermission(id, "sql")) {
            return errorResponse(id, "PERMISSION_DENIED", "The requested permission was denied.")
        }
        val host = hostServices ?: return errorResponse(
            id,
            "NOT_SUPPORTED",
            "The SQL service is not configured."
        )
        val driver = args.opt("driver")
        val url = args.opt("url")
        if (driver !is String || url !is String) {
            return errorResponse(id, "INVALID_ARGS", "driver and url are required.")
        }
        val connectionId = try {
            host.sqlOpen(driver, url)
        } catch (error: KSMHostException) {
            return errorResponse(id, error.code, error.message)
        } ?: return errorResponse(
            id,
            "NOT_SUPPORTED",
            "The requested SQL driver is not available."
        )
        return successResponse(
            id,
            JSONObject().put("connectionId", connectionId)
        )
    }

    private fun sqlQuery(id: Any?, args: JSONObject): String {
        if (!requirePermission(id, "sql")) {
            return errorResponse(id, "PERMISSION_DENIED", "The requested permission was denied.")
        }
        val host = hostServices ?: return errorResponse(
            id,
            "NOT_SUPPORTED",
            "The SQL service is not configured."
        )
        val connectionId = args.opt("connectionId")
        val statement = args.opt("statement")
        if (connectionId !is String || statement !is String) {
            return errorResponse(id, "INVALID_ARGS", "connectionId and statement are required.")
        }
        val params = sqlParams(id, args) ?: return errorResponse(
            id,
            "INVALID_ARGS",
            "params must contain only strings, numbers, booleans or null."
        )
        val result = try {
            host.sqlQuery(connectionId, statement, params)
        } catch (error: KSMHostException) {
            return errorResponse(id, error.code, error.message)
        } ?: return errorResponse(
            id,
            "IO_ERROR",
            "The SQL query could not be completed."
        )
        val rows = JSONArray()
        for (row in result.rows) {
            val value = JSONObject()
            for (index in result.columns.indices) {
                value.put(
                    result.columns[index],
                    row.getOrNull(index) ?: JSONObject.NULL
                )
            }
            rows.put(value)
        }
        return successResponse(
            id,
            JSONObject()
                .put("columns", JSONArray(result.columns))
                .put("rows", rows)
        )
    }

    private fun sqlExecute(id: Any?, args: JSONObject): String {
        if (!requirePermission(id, "sql")) {
            return errorResponse(id, "PERMISSION_DENIED", "The requested permission was denied.")
        }
        val host = hostServices ?: return errorResponse(
            id,
            "NOT_SUPPORTED",
            "The SQL service is not configured."
        )
        val connectionId = args.opt("connectionId")
        val statement = args.opt("statement")
        if (connectionId !is String || statement !is String) {
            return errorResponse(id, "INVALID_ARGS", "connectionId and statement are required.")
        }
        val params = sqlParams(id, args) ?: return errorResponse(
            id,
            "INVALID_ARGS",
            "params must contain only strings, numbers, booleans or null."
        )
        val result = try {
            host.sqlExecute(connectionId, statement, params)
        } catch (error: KSMHostException) {
            return errorResponse(id, error.code, error.message)
        } ?: return errorResponse(
            id,
            "IO_ERROR",
            "The SQL statement could not be executed."
        )
        return successResponse(
            id,
            JSONObject()
                .put("rowsAffected", result.rowsAffected)
                .put("lastInsertId", result.lastInsertId ?: JSONObject.NULL)
        )
    }

    private fun sqlClose(id: Any?, args: JSONObject): String {
        if (!requirePermission(id, "sql")) {
            return errorResponse(id, "PERMISSION_DENIED", "The requested permission was denied.")
        }
        val host = hostServices ?: return errorResponse(
            id,
            "NOT_SUPPORTED",
            "The SQL service is not configured."
        )
        val connectionId = args.opt("connectionId")
        if (connectionId !is String) {
            return errorResponse(id, "INVALID_ARGS", "connectionId is required.")
        }
        return successResponse(
            id,
            JSONObject().put("closed", host.sqlClose(connectionId))
        )
    }

    private fun sqlParams(id: Any?, args: JSONObject): List<Any?>? {
        if (!args.has("params")) {
            return emptyList()
        }
        val raw = args.optJSONArray("params") ?: return null
        val values = mutableListOf<Any?>()
        for (index in 0 until raw.length()) {
            values.add(
                when (val value = raw.opt(index)) {
                    null,
                    JSONObject.NULL -> null
                    is String,
                    is Boolean,
                    is Number -> value
                    else -> return null
                }
            )
        }
        return values
    }

    private fun requirePermission(id: Any?, permission: String): Boolean {
        return permission in grantedPermissions
    }

    private fun frameworkPluginIds(): List<String> {
        val owners = linkedMapOf<String, String>()
        for ((pluginId, pluginCommands) in
            KSMGeneratedContract.pluginCommands) {
            for (command in pluginCommands) {
                owners[command] = pluginId
            }
        }
        val derived = capabilityCommands.mapNotNull { command ->
            owners[command]
        }.distinct()
        if (frameworkPlugins.isEmpty()) {
            return derived
        }
        val requested = frameworkPlugins.toSet()
        return derived.filter { pluginId -> pluginId in requested }
    }

    private fun enabledFrameworkPlugins(
        pluginIds: Collection<String>
    ): List<KSMPlugin> {
        val available = ksmDefaultFrameworkPlugins()
        if (pluginIds.isEmpty()) {
            return available
        }
        val requested = pluginIds.toSet()
        val enabledCommands = KSMGeneratedContract.pluginCommands
            .filterKeys { pluginId -> pluginId in requested }
            .values
            .flatten()
            .toSet()
        if (enabledCommands.isEmpty()) {
            return available
        }
        return available.filter { plugin ->
            plugin.commands.any { command -> command in enabledCommands }
        }
    }

    private fun capabilityPluginObjects(): JSONArray {
        return JSONArray().apply {
            frameworkPluginIds().forEach { id ->
                val metadata = KSMGeneratedContract.pluginMetadata
                    .optJSONObject(id)
                put(
                    JSONObject()
                        .put("id", id)
                        .put("name", metadata?.optString("name", id) ?: id)
                        .put("version", metadata?.optString("version", "0.0.0") ?: "0.0.0")
                        .put(
                            "description",
                            metadata?.optString("description", "") ?: ""
                        )
                        .put("enabled", true)
                )
            }
        }
    }

    private fun appPluginObjects(): JSONArray {
        return JSONArray().apply {
            appPluginRegistry.ids.forEach { id ->
                put(
                    JSONObject()
                        .put("id", id)
                        .put("name", appPluginRegistry.pluginName(id))
                        .put("version", appPluginRegistry.pluginVersion(id))
                        .put(
                            "description",
                            appPluginRegistry.pluginDescription(id)
                        )
                        .put("enabled", true)
                )
            }
        }
    }

    private fun textResponse(id: Any?, value: String, path: String): String {
        if (value.toByteArray(Charsets.UTF_8).size <= MAX_INLINE_TEXT_BYTES) {
            return successResponse(id, value)
        }
        if (path.startsWith("app://tmp/read-")) {
            return successResponse(id, JSONObject().put("file", path))
        }
        val fs = fileSystem ?: return errorResponse(
            id,
            "NOT_SUPPORTED",
            "The filesystem is not configured."
        )
        val file = fs.createTemporaryText(value) ?: return errorResponse(
            id,
            "IO_ERROR",
            "The large text result could not be staged."
        )
        return successResponse(id, JSONObject().put("file", file))
    }

    private fun successResponse(id: Any?, data: Any): String {
        return JSONObject()
            .put("type", "response")
            .put("id", id ?: JSONObject.NULL)
            .put("ok", true)
            .put("data", data)
            .toString()
    }

    private fun errorResponse(id: Any?, code: String, message: String): String {
        return JSONObject()
            .put("type", "response")
            .put("id", id ?: JSONObject.NULL)
            .put("ok", false)
            .put("error", JSONObject().put("code", code).put("message", message))
            .toString()
    }

    private fun Any?.isJsonObject(): Boolean {
        return this is JSONObject
    }
}
