export class MatchmakingError extends Error {
  constructor(code, message = code, details = undefined) {
    super(message);
    this.name = 'MatchmakingError';
    this.code = code;
    this.details = details;
  }
}

const domainFailures = new WeakSet();

export const domainError = (code, message, details) => {
  const error = new MatchmakingError(code, message, details);
  domainFailures.add(error);
  return error;
};

export const isDomainError = (error) => domainFailures.has(error);
export const fail = (code, message, details) => { throw domainError(code, message, details); };
