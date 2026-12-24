export { unicxx } from './generated/Index';

export interface UniCxxHttpRequest {
  method: string;
  url: string;
  headers: Record<string, string>;
  body?: ArrayBuffer;
  timeoutMs: number;
}

export interface UniCxxHttpResponse {
  statusCode: number;
  headers?: Record<string, string>;
  body?: ArrayBuffer | string;
  transportError?: string;
}

export interface UniCxxHttpCall {
  cancel(): void;
}

export interface UniCxxHttpClient {
  send(
    request: UniCxxHttpRequest,
    callback: (response: UniCxxHttpResponse) => void
  ): UniCxxHttpCall;
}

export declare function setHttpClient(client?: UniCxxHttpClient): void;
