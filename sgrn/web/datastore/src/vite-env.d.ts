// src/vite-env.d.ts
/// <reference types="vite/client" />

declare module "*?worker" {
    const worker_constructor: {
        new (): Worker;
    };
    export default worker_constructor;
}
