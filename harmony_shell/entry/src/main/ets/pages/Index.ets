import { unicxx } from 'libunicxx';

function formatYuan(cents: number): string {
  return `¥${(cents / 100).toFixed(2)}`;
}

@Preview
@Entry
@ComponentV2
struct Index {
  private controller = new unicxx.refund.RefundController('ORD2026122301');

  @Local state: unicxx.refund.RefundState = {
    pageStatus: unicxx.refund.RefundPageStatus.IDLE,
    orderId: 'ORD2026122301',
    tickets: [],
    reasons: [],
    selectedTicketIds: [],
    selectedReasonCode: '',
    isQuoting: false,
    isSubmitting: false,
    canSubmit: false
  };
  @Local remark: string = '';
  @Local toastMessage: string = '';

  aboutToAppear(): void {
    this.controller.subscribe({
      onStateChanged: (nextState) => {
        this.state = nextState;
      },
      onToast: (message) => {
        this.toastMessage = message;
        try {
          this.getUIContext().getPromptAction().showToast({ message });
        } catch (error) {
          // TODO: Implement error handling.
        }
      },
      onSubmitSucceeded: (refundNo) => {
        this.toastMessage = `退票申请已提交：${refundNo}`;
        try {
          this.getUIContext().getPromptAction().showToast({ message: this.toastMessage });
        } catch (error) {
          // TODO: Implement error handling.
        }
      }
    });
    this.controller.load();
  }

  aboutToDisappear(): void {
    this.controller.dispose();
  }

  private isTicketSelected(ticketId: string): boolean {
    return this.state.selectedTicketIds.includes(ticketId);
  }

  build() {
    Scroll() {
      Column({ space: 14 }) {
        Text(`退票申请 · ${this.state.orderId}`)
          .fontSize(22)
          .fontWeight(FontWeight.Bold)
          .width('100%')

        if (this.state.pageStatus === unicxx.refund.RefundPageStatus.LOADING ||
          this.state.pageStatus === unicxx.refund.RefundPageStatus.IDLE) {
          Column({ space: 12 }) {
            LoadingProgress().width(36).height(36)
            Text('正在加载订单信息...').fontSize(15).fontColor('#666666')
          }
          .width('100%')
          .padding({ top: 48, bottom: 48 })
          .alignItems(HorizontalAlign.Center)
        } else if (this.state.pageStatus === unicxx.refund.RefundPageStatus.LOAD_ERROR) {
          Column({ space: 12 }) {
            Text(`加载失败：${this.state.loadErrorMessage ?? '网络异常'}`)
              .fontSize(15)
              .fontColor(Color.Red)
            Button('重新加载')
              .onClick(() => {
                this.controller.load();
              })
          }
          .width('100%')
          .padding({ top: 48, bottom: 48 })
          .alignItems(HorizontalAlign.Center)
        } else {
          // 1. 选择退票车票
          Column({ space: 8 }) {
            Text('选择退票车票').fontSize(16).fontWeight(FontWeight.Medium).width('100%')
            ForEach(this.state.tickets, (ticket: unicxx.refund.RefundTicketItem) => {
              Row() {
                Column({ space: 4 }) {
                  Text(`${ticket.passengerName} · ${ticket.seatLabel}`)
                    .fontSize(15)
                    .fontColor(ticket.refundable ? '#222222' : '#999999')
                  Text(`票价 ${formatYuan(ticket.paidCents)}${ticket.refundable ? '' : '（不可退）'}`)
                    .fontSize(13)
                    .fontColor('#666666')
                }
                .layoutWeight(1)
                .alignItems(HorizontalAlign.Start)

                Text(this.isTicketSelected(ticket.ticketId) ? '已选' : (ticket.refundable ? '未选' : '不可退'))
                  .fontSize(13)
                  .fontColor(this.isTicketSelected(ticket.ticketId) ? '#0A59F7' : '#888888')
              }
              .width('100%')
              .padding(12)
              .backgroundColor(this.isTicketSelected(ticket.ticketId) ? '#EEF4FF' : '#F7F8FA')
              .borderRadius(10)
              .onClick(() => {
                this.controller.toggleTicket(ticket.ticketId);
              })
            }, (ticket: unicxx.refund.RefundTicketItem) => ticket.ticketId)
          }
          .width('100%')

          // 2. 选择退票原因
          Column({ space: 8 }) {
            Text('退票原因').fontSize(16).fontWeight(FontWeight.Medium).width('100%')
            ForEach(this.state.reasons, (reason: unicxx.refund.RefundReasonOption) => {
              Row() {
                Text(reason.label)
                  .fontSize(14)
                  .fontColor('#222222')
                  .layoutWeight(1)
                Text(this.state.selectedReasonCode === reason.code ? '●' : '○')
                  .fontSize(16)
                  .fontColor(this.state.selectedReasonCode === reason.code ? '#0A59F7' : '#999999')
              }
              .width('100%')
              .padding(12)
              .backgroundColor(this.state.selectedReasonCode === reason.code ? '#EEF4FF' : '#F7F8FA')
              .borderRadius(10)
              .onClick(() => {
                this.controller.selectReason(reason.code);
              })
            }, (reason: unicxx.refund.RefundReasonOption) => reason.code)
          }
          .width('100%')

          // 3. 退票备注
          Column({ space: 8 }) {
            Text('退票备注（选填）').fontSize(16).fontWeight(FontWeight.Medium).width('100%')
            TextInput({ placeholder: '请输入补充说明', text: this.remark })
              .onChange((value: string) => {
                this.remark = value;
              })
              .width('100%')
          }
          .width('100%')

          // 4. 实时试算结果
          Column({ space: 6 }) {
            if (this.state.isQuoting) {
              Text('正在试算退款金额...').fontSize(14).fontColor('#0A59F7')
            } else if (this.state.refundAmountCents !== undefined) {
              Text(`手续费：${formatYuan(this.state.feeCents ?? 0)}`).fontSize(14).fontColor('#666666')
              Text(`预计退还：${formatYuan(this.state.refundAmountCents)}`)
                .fontSize(18)
                .fontWeight(FontWeight.Bold)
                .fontColor('#D93025')
            } else {
              Text('请选择车票与退票原因以试算退款金额').fontSize(14).fontColor('#888888')
            }
          }
          .width('100%')
          .padding(14)
          .backgroundColor('#FFF9F2')
          .borderRadius(10)
          .alignItems(HorizontalAlign.Start)

          if (this.state.submittedRefundNo !== undefined) {
            Text(`退票申请成功，退票单号：${this.state.submittedRefundNo}`)
              .fontSize(15)
              .fontColor('#137333')
              .width('100%')
              .padding(12)
              .backgroundColor('#E6F4EA')
              .borderRadius(10)
          }

          if (this.toastMessage.length > 0) {
            Text(this.toastMessage)
              .fontSize(13)
              .fontColor('#666666')
              .width('100%')
          }

          // 5. 提交按钮
          Button(this.state.isSubmitting ? '提交中...' :
            (this.state.submittedRefundNo !== undefined ? '已提交' : '提交退票申请'))
            .width('100%')
            .height(44)
            .enabled(this.state.canSubmit)
            .onClick(() => {
              this.controller.submit(this.remark);
            })
        }
      }
      .padding(20)
      .width('100%')
    }
    .width('100%')
    .height('100%')
  }
}
