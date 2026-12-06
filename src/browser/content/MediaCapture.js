// Qt WebEngine returns no audio track when a page asks for camera and microphone in one
// getUserMedia() call, although each device works on its own. Request them separately and
// return one stream with both tracks, as other browsers do.
(function () {
    'use strict';
    const devices = navigator.mediaDevices;
    if (!devices || typeof devices.getUserMedia !== 'function') return;
    const getUserMedia = devices.getUserMedia.bind(devices);

    function stop(stream) {
        stream.getTracks().forEach(function (track) { track.stop(); });
    }

    function combined(constraints) {
        if (!constraints || !constraints.audio || !constraints.video) return getUserMedia(constraints);
        return getUserMedia({ video: constraints.video }).then(function (video) {
            return getUserMedia({ audio: constraints.audio }).then(function (audio) {
                return new MediaStream(video.getVideoTracks().concat(audio.getAudioTracks()));
            }, function (error) {
                stop(video);
                throw error;
            });
        });
    }

    Object.defineProperty(devices, 'getUserMedia', {
        value: function getUserMedia(constraints) { return combined(constraints); },
        configurable: true,
        writable: true
    });
})();
