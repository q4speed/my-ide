<template>
  <section class="counter">
    <!-- 注释中的 <script> 不会切换语言 -->
    <button v-if="visible" @click="increment" :disabled="count > 10">
      {{ title.toUpperCase() }} · {{ count + 1 }}
    </button>
  </section>
</template>

<script
  setup lang="ts">
import { ref } from 'vue'
const title: string = '你好 Vue'
const count = ref(0)
const visible = true
function increment() {
  count.value += 1
}
</script>

<style scoped lang="scss">
$accent: #56a8f5;
.counter {
  color: $accent;
  padding: 12px;
  button:hover { opacity: 0.8; }
}
</style>
