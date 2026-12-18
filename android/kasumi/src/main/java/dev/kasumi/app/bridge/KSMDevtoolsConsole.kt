package dev.kasumi.app.bridge

import android.app.Activity
import android.app.Dialog
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.ColorDrawable
import android.os.Handler
import android.os.Looper
import android.text.InputType
import android.view.Gravity
import android.view.KeyEvent
import android.view.View
import android.view.ViewGroup
import android.view.WindowManager
import android.view.inputmethod.EditorInfo
import android.webkit.ConsoleMessage
import android.webkit.WebView
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import java.util.concurrent.CopyOnWriteArrayList

/**
 * Android 宿主内的 WebDevTools：捕获 WebView 控制台日志并支持执行 JavaScript。
 * 同时保留 WebView 远程调试开关（adb forward + chrome://inspect）。
 */
object KSMDevtoolsConsole {
    private const val MAX_LOGS = 400
    private const val BACKGROUND = 0xFF0F1014.toInt()
    private const val SURFACE = 0xFF1A1C22.toInt()
    private const val TEXT = 0xFFF4F4F5.toInt()
    private const val MUTED = 0xFFA1A1AA.toInt()
    private const val ACCENT = 0xFF60A5FA.toInt()

    private val buffer = KSMDevtoolsLogBuffer(MAX_LOGS)
    private val webViews = CopyOnWriteArrayList<WebView>()
    private val mainHandler = Handler(Looper.getMainLooper())
    private var dialog: Dialog? = null
    private var outputView: TextView? = null
    private var scrollView: ScrollView? = null

    fun attach(webView: WebView) {
        if (!webViews.contains(webView)) {
            webViews.add(webView)
        }
    }

    fun detach(webView: WebView) {
        webViews.remove(webView)
        if (webViews.isEmpty()) {
            dismiss()
        }
    }

    fun record(message: ConsoleMessage) {
        val level = when (message.messageLevel()) {
            ConsoleMessage.MessageLevel.ERROR -> "ERR"
            ConsoleMessage.MessageLevel.WARNING -> "WARN"
            ConsoleMessage.MessageLevel.DEBUG -> "DBG"
            ConsoleMessage.MessageLevel.TIP -> "TIP"
            else -> "LOG"
        }
        val source = message.sourceId()
            ?.substringAfterLast('/')
            ?.takeIf { it.isNotBlank() }
        val suffix = if (source != null) {
            " ($source:${message.lineNumber()})"
        } else {
            ""
        }
        append(level, message.message().orEmpty() + suffix)
    }

    fun append(level: String, message: String) {
        val line = buffer.add(level, message)
        onMain {
            val view = outputView ?: return@onMain
            if (view.text.isNotEmpty()) {
                view.append("\n")
            }
            view.append(line)
            scrollToBottom()
        }
    }

    fun setVisible(activity: Activity, visible: Boolean) {
        onMain {
            if (!visible) {
                dismissOnMain()
                return@onMain
            }
            if (dialog?.isShowing == true) {
                return@onMain
            }
            if (activity.isFinishing || activity.isDestroyed) {
                return@onMain
            }
            showOnMain(activity)
        }
    }

    fun dismiss() {
        onMain { dismissOnMain() }
    }

    private fun dismissOnMain() {
        val current = dialog
        dialog = null
        outputView = null
        scrollView = null
        if (current != null && current.isShowing) {
            current.dismiss()
        }
    }

    private fun onMain(block: () -> Unit) {
        if (Looper.myLooper() == Looper.getMainLooper()) {
            block()
        } else {
            mainHandler.post(block)
        }
    }

    private fun scrollToBottom() {
        val view = outputView ?: return
        scrollView?.post {
            view.parent?.let { parent ->
                (parent as? ScrollView)?.fullScroll(View.FOCUS_DOWN)
            }
        }
    }

    private fun showOnMain(activity: Activity) {
        val density = activity.resources.displayMetrics.density
        val dp: (Int) -> Int = { value -> (value * density).toInt() }

        val root = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(BACKGROUND)
            setPadding(dp(14), dp(14), dp(14), dp(12))
        }

        val header = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val heading = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            layoutParams = LinearLayout.LayoutParams(
                0,
                ViewGroup.LayoutParams.WRAP_CONTENT,
                1f
            )
        }
        heading.addView(TextView(activity).apply {
            text = "WebDevTools"
            setTextColor(TEXT)
            textSize = 16f
            setTypeface(typeface, Typeface.BOLD)
        })
        heading.addView(TextView(activity).apply {
            text = "控制台日志 · JavaScript 执行 · 远程调试已开启"
            setTextColor(MUTED)
            textSize = 11f
        })
        header.addView(heading)
        val closeButton = actionButton(activity, "关闭", dp)
        closeButton.setOnClickListener { dismissOnMain() }
        header.addView(closeButton)
        root.addView(header)

        val toolbar = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            setPadding(0, dp(10), 0, dp(8))
        }
        val reloadButton = actionButton(
            activity,
            "重载页面",
            dp,
            withMargin = false
        )
        reloadButton.setOnClickListener { webViews.lastOrNull()?.reload() }
        toolbar.addView(reloadButton)
        val clearButton = actionButton(activity, "清空", dp)
        clearButton.setOnClickListener {
            buffer.clear()
            outputView?.text = ""
        }
        toolbar.addView(clearButton)
        root.addView(toolbar)

        val scroll = ScrollView(activity).apply {
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                0,
                1f
            )
            setBackgroundColor(SURFACE)
        }
        val output = TextView(activity).apply {
            setTextColor(TEXT)
            setTypeface(Typeface.MONOSPACE)
            textSize = 11f
            setTextIsSelectable(true)
            setPadding(dp(10), dp(10), dp(10), dp(10))
            text = buffer.snapshot()
            layoutParams = ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            )
        }
        scroll.addView(output)
        root.addView(scroll)

        val inputRow = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, dp(10), 0, 0)
        }
        lateinit var execute: () -> Unit
        val input = EditText(activity).apply {
            hint = "输入 JavaScript 表达式"
            setHintTextColor(MUTED)
            setTextColor(TEXT)
            textSize = 13f
            setSingleLine(true)
            inputType = InputType.TYPE_CLASS_TEXT or
                InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
            imeOptions = EditorInfo.IME_ACTION_GO
            setBackgroundColor(SURFACE)
            setPadding(dp(10), dp(8), dp(10), dp(8))
            layoutParams = LinearLayout.LayoutParams(
                0,
                ViewGroup.LayoutParams.WRAP_CONTENT,
                1f
            )
        }
        execute = {
            val script = input.text.toString().trim()
            if (script.isNotEmpty()) {
                val webView = webViews.lastOrNull()
                if (webView == null) {
                    append("WARN", "没有可执行的 WebView")
                } else {
                    append("EVAL", "› $script")
                    input.setText("")
                    webView.post {
                        webView.evaluateJavascript(script) { result ->
                            append("RESULT", "‹ ${result ?: "undefined"}")
                        }
                    }
                }
            }
        }
        input.setOnEditorActionListener { _, actionId, event ->
            val enter = event?.keyCode == KeyEvent.KEYCODE_ENTER &&
                event.action == KeyEvent.ACTION_DOWN
            if (actionId == EditorInfo.IME_ACTION_GO || enter) {
                execute()
                true
            } else {
                false
            }
        }
        val runButton = actionButton(activity, "执行", dp, filled = true)
        runButton.setOnClickListener { execute() }
        inputRow.addView(input)
        inputRow.addView(runButton)
        root.addView(inputRow)

        val created = Dialog(activity).apply {
            requestWindowFeature(android.view.Window.FEATURE_NO_TITLE)
            setContentView(root)
            setOnDismissListener {
                dialog = null
                outputView = null
                scrollView = null
            }
            window?.apply {
                setBackgroundDrawable(ColorDrawable(BACKGROUND))
                setLayout(
                    WindowManager.LayoutParams.MATCH_PARENT,
                    WindowManager.LayoutParams.MATCH_PARENT
                )
                setSoftInputMode(
                    WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE
                )
            }
        }
        dialog = created
        outputView = output
        scrollView = scroll
        created.show()
        created.window?.setLayout(
            WindowManager.LayoutParams.MATCH_PARENT,
            WindowManager.LayoutParams.MATCH_PARENT
        )
        scrollToBottom()
    }

    private fun actionButton(
        activity: Activity,
        label: String,
        dp: (Int) -> Int,
        filled: Boolean = false,
        withMargin: Boolean = true
    ): TextView {
        return TextView(activity).apply {
            text = label
            textSize = 12f
            gravity = Gravity.CENTER
            setTextColor(if (filled) Color.BLACK else TEXT)
            setBackgroundColor(if (filled) ACCENT else SURFACE)
            setPadding(dp(12), dp(8), dp(12), dp(8))
            isClickable = true
            isFocusable = true
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT
            ).apply {
                if (withMargin) {
                    marginStart = dp(6)
                }
            }
        }
    }
}
