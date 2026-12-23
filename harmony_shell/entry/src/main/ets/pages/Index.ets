import { unicxx } from 'libunicxx';
import { JSON } from '@kit.ArkTS';

@Preview
@Entry
@ComponentV2
struct Index {
  private store = new unicxx.demo.DemoStore();

  aboutToAppear(): void {

    this.store.subscribe({
      onStateChanged: (state) => {
        console.log(`status: ${state.status}`);
      }
    });
  }

  aboutToDisappear(): void {
    this.store.destroy()
  }

  build() {
    Column() {
      Button("Uni Cxx Sample")
        .onClick((event) => {
          this.store.refresh()
        })
    }
    .justifyContent(FlexAlign.Center)
    .alignItems(HorizontalAlign.Center)
    .width('100%')
    .height('100%')
  }
}
