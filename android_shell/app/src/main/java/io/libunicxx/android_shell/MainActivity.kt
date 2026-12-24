package io.libunicxx.android_shell

import android.os.Bundle
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import io.libunicxx.UniCxx
import io.libunicxx.android_shell.ui.theme.Android_shellTheme
import io.unicxx.refund.RefundController
import io.unicxx.refund.RefundObserver
import io.unicxx.refund.RefundPageStatus
import io.unicxx.refund.RefundState
import java.util.Locale

private const val DEFAULT_ORDER_ID = "ORD2026122301"

private fun formatYuan(cents: Long): String {
    return String.format(Locale.US, "¥%.2f", cents / 100.0)
}

private fun initialRefundState(orderId: String): RefundState {
    return RefundState(
        pageStatus = RefundPageStatus.IDLE,
        orderId = orderId,
        loadErrorMessage = null,
        tickets = emptyList(),
        reasons = emptyList(),
        selectedTicketIds = emptyList(),
        selectedReasonCode = "",
        isQuoting = false,
        refundAmountCents = null,
        feeCents = null,
        isSubmitting = false,
        canSubmit = false,
        submittedRefundNo = null,
    )
}

private val appOkHttpClient by lazy { OkHttpUniCxxClient() }

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        UniCxx.setHttpClient(appOkHttpClient)
        enableEdgeToEdge()
        setContent {
            Android_shellTheme {
                Scaffold(modifier = Modifier.fillMaxSize()) { innerPadding ->
                    RefundScreen(
                        orderId = DEFAULT_ORDER_ID,
                        modifier = Modifier.padding(innerPadding),
                    )
                }
            }
        }
    }
}

@Composable
fun RefundScreen(
    orderId: String,
    modifier: Modifier = Modifier,
) {
    val context = LocalContext.current
    val controller = remember(orderId) { RefundController(orderId) }
    var refundState by remember(orderId) { mutableStateOf(initialRefundState(orderId)) }
    var remark by remember(orderId) { mutableStateOf("") }
    var toastMessage by remember(orderId) { mutableStateOf("") }

    DisposableEffect(controller) {
        controller.subscribe(object : RefundObserver {
            override fun onStateChanged(state: RefundState) {
                refundState = state
            }

            override fun onToast(message: String) {
                toastMessage = message
                Toast.makeText(context, message, Toast.LENGTH_SHORT).show()
            }

            override fun onSubmitSucceeded(refundNo: String) {
                val message = "退票申请已提交：$refundNo"
                toastMessage = message
                Toast.makeText(context, message, Toast.LENGTH_SHORT).show()
            }
        })
        controller.load()

        onDispose {
            controller.close()
        }
    }

    val state = refundState
    Column(
        modifier = modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(20.dp),
        verticalArrangement = Arrangement.spacedBy(14.dp),
    ) {
        Text(
            text = "退票申请 · ${state.orderId}",
            fontSize = 22.sp,
            fontWeight = FontWeight.Bold,
            modifier = Modifier.fillMaxWidth(),
        )

        when (state.pageStatus) {
            RefundPageStatus.IDLE,
            RefundPageStatus.LOADING,
            -> {
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(vertical = 48.dp),
                    horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.spacedBy(12.dp),
                ) {
                    CircularProgressIndicator(modifier = Modifier.size(36.dp))
                    Text(
                        text = "正在加载订单信息...",
                        fontSize = 15.sp,
                        color = Color(0xFF666666),
                    )
                }
            }

            RefundPageStatus.LOAD_ERROR -> {
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(vertical = 48.dp),
                    horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.spacedBy(12.dp),
                ) {
                    Text(
                        text = "加载失败：${state.loadErrorMessage ?: "网络异常"}",
                        fontSize = 15.sp,
                        color = Color(0xFFD93025),
                    )
                    Button(onClick = { controller.load() }) {
                        Text("重新加载")
                    }
                }
            }

            RefundPageStatus.READY -> {
                // 1. 选择退票车票
                Column(
                    modifier = Modifier.fillMaxWidth(),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    Text(
                        text = "选择退票车票",
                        fontSize = 16.sp,
                        fontWeight = FontWeight.Medium,
                    )
                    state.tickets.forEach { ticket ->
                        val isSelected = state.selectedTicketIds.contains(ticket.ticketId)
                        Row(
                            modifier = Modifier
                                .fillMaxWidth()
                                .clip(RoundedCornerShape(10.dp))
                                .background(
                                    if (isSelected) Color(0xFFEEF4FF) else Color(0xFFF7F8FA),
                                )
                                .clickable { controller.toggleTicket(ticket.ticketId) }
                                .padding(12.dp),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Column(
                                modifier = Modifier.weight(1f),
                                verticalArrangement = Arrangement.spacedBy(4.dp),
                            ) {
                                Text(
                                    text = "${ticket.passengerName} · ${ticket.seatLabel}",
                                    fontSize = 15.sp,
                                    color = if (ticket.refundable) Color(0xFF222222) else Color(0xFF999999),
                                )
                                Text(
                                    text = "票价 ${formatYuan(ticket.paidCents)}${if (ticket.refundable) "" else "（不可退）"}",
                                    fontSize = 13.sp,
                                    color = Color(0xFF666666),
                                )
                            }
                            Text(
                                text = when {
                                    isSelected -> "已选"
                                    ticket.refundable -> "未选"
                                    else -> "不可退"
                                },
                                fontSize = 13.sp,
                                color = if (isSelected) Color(0xFF0A59F7) else Color(0xFF888888),
                            )
                        }
                    }
                }

                // 2. 选择退票原因
                Column(
                    modifier = Modifier.fillMaxWidth(),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    Text(
                        text = "退票原因",
                        fontSize = 16.sp,
                        fontWeight = FontWeight.Medium,
                    )
                    state.reasons.forEach { reason ->
                        val isSelected = state.selectedReasonCode == reason.code
                        Row(
                            modifier = Modifier
                                .fillMaxWidth()
                                .clip(RoundedCornerShape(10.dp))
                                .background(
                                    if (isSelected) Color(0xFFEEF4FF) else Color(0xFFF7F8FA),
                                )
                                .clickable { controller.selectReason(reason.code) }
                                .padding(12.dp),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Text(
                                text = reason.label,
                                fontSize = 14.sp,
                                color = Color(0xFF222222),
                                modifier = Modifier.weight(1f),
                            )
                            Text(
                                text = if (isSelected) "●" else "○",
                                fontSize = 16.sp,
                                color = if (isSelected) Color(0xFF0A59F7) else Color(0xFF999999),
                            )
                        }
                    }
                }

                // 3. 退票备注
                Column(
                    modifier = Modifier.fillMaxWidth(),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    Text(
                        text = "退票备注（选填）",
                        fontSize = 16.sp,
                        fontWeight = FontWeight.Medium,
                    )
                    OutlinedTextField(
                        value = remark,
                        onValueChange = { remark = it },
                        placeholder = { Text("请输入补充说明") },
                        singleLine = true,
                        modifier = Modifier.fillMaxWidth(),
                    )
                }

                // 4. 实时试算结果
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .clip(RoundedCornerShape(10.dp))
                        .background(Color(0xFFFFF9F2))
                        .padding(14.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    val refundAmount = state.refundAmountCents
                    when {
                        state.isQuoting -> {
                            Text(
                                text = "正在试算退款金额...",
                                fontSize = 14.sp,
                                color = Color(0xFF0A59F7),
                            )
                        }

                        refundAmount != null -> {
                            Text(
                                text = "手续费：${formatYuan(state.feeCents ?: 0L)}",
                                fontSize = 14.sp,
                                color = Color(0xFF666666),
                            )
                            Text(
                                text = "预计退还：${formatYuan(refundAmount)}",
                                fontSize = 18.sp,
                                fontWeight = FontWeight.Bold,
                                color = Color(0xFFD93025),
                            )
                        }

                        else -> {
                            Text(
                                text = "请选择车票与退票原因以试算退款金额",
                                fontSize = 14.sp,
                                color = Color(0xFF888888),
                            )
                        }
                    }
                }

                state.submittedRefundNo?.let { refundNo ->
                    Text(
                        text = "退票申请成功，退票单号：$refundNo",
                        fontSize = 15.sp,
                        color = Color(0xFF137333),
                        modifier = Modifier
                            .fillMaxWidth()
                            .clip(RoundedCornerShape(10.dp))
                            .background(Color(0xFFE6F4EA))
                            .padding(12.dp),
                    )
                }

                if (toastMessage.isNotEmpty()) {
                    Text(
                        text = toastMessage,
                        fontSize = 13.sp,
                        color = Color(0xFF666666),
                        modifier = Modifier.fillMaxWidth(),
                    )
                }

                // 5. 提交按钮
                val submitLabel = when {
                    state.isSubmitting -> "提交中..."
                    state.submittedRefundNo != null -> "已提交"
                    else -> "提交退票申请"
                }
                Button(
                    onClick = { controller.submit(remark) },
                    enabled = state.canSubmit,
                    modifier = Modifier
                        .fillMaxWidth()
                        .height(44.dp),
                ) {
                    Text(submitLabel)
                }
            }
        }
    }
}
