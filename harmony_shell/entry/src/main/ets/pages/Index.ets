import { unicxx } from 'libunicxx';

@Preview
@Entry
@ComponentV2
struct Index {
  private store = new unicxx.demo.DemoStore();
  @Local statusText: string = 'IDLE';
  @Local uuidText: string = '-';
  @Local errorText: string = '';

  aboutToAppear(): void {
    this.store.subscribe({
      onStateChanged: (state) => {
        const labels = ['IDLE', 'LOADING', 'READY', 'ERROR'];
        this.statusText = labels[state.status] ?? String(state.status);
        this.uuidText = state.uuid ?? '-';
        this.errorText = state.errorMessage ?? '';
      }
    });
  }

  aboutToDisappear(): void {
    this.store.destroy();
  }

  build() {
    Column({ space: 16 }) {
      Text(`Status: ${this.statusText}`)
        .fontSize(18)
      Text(`UUID: ${this.uuidText}`)
        .fontSize(16)
      if (this.errorText.length > 0) {
        Text(`Error: ${this.errorText}`)
          .fontSize(14)
          .fontColor(Color.Red)
      }
      Button('Fetch UUID')
        .onClick(() => {
          this.store.fetchUuid();
        })
    }
    .justifyContent(FlexAlign.Center)
    .alignItems(HorizontalAlign.Center)
    .width('100%')
    .height('100%')
    .padding(24)
  }
}
