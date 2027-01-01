declare module "*?worker" {
    const worker_constructor: {
        new (): Worker;
    };
    export default worker_constructor;
}
