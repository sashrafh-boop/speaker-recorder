# स्पीकर रिकॉर्डर

स्पीकर में चल रही आवाज़ को MP3 में रिकॉर्ड करने वाला ऐप: https://sashrafh-boop.github.io/speaker-recorder/

कंप्यूटर पर Chrome या Edge में चलता है। रिकॉर्डिंग कंप्यूटर पर ही रहती है, कहीं अपलोड नहीं होती।

MP3 एन्कोडर: [lamejs](https://github.com/shijinyu/lamejs) 1.2.7 (LGPL), `index.html` में बिना बदलाव शामिल।

## Windows प्रोग्राम

[SpeakerRecorder.exe](https://sashrafh-boop.github.io/speaker-recorder/SpeakerRecorder.exe) सीधे स्पीकर से रिकॉर्ड करता है। कोड `windows/` में है। इसमें [LAME](https://lame.sourceforge.io) 3.100 (LGPL) और [miniaudio](https://miniaud.io) 0.11.22 शामिल हैं।
