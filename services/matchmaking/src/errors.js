export class MatchmakingError extends Error {
  constructor(code, message = code, details = undefined) {
    super(message);
    this.name = 'MatchmakingError';
    this.code = code;
    this.details = details;
  }
}

export const fail = (code, message, details) => {
  throw new MatchmakingError(code, message, details);
};
